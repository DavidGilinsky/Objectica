// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/tls.cpp
// Purpose:       A self-signed certificate for the review server, made on
//                first use through OpenSSL, and the names this machine is
//                reached by.
// Created:       2026-12-18
// Last Modified: 2026-12-18
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "tls.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <stdexcept>

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

namespace objectica {

namespace {

// Owners that free OpenSSL's objects when they go out of scope.
struct Free_key {
    // Frees a key.
    void operator()(EVP_PKEY *p) const
    {
        EVP_PKEY_free(p);
    }
};
struct Free_cert {
    // Frees a certificate.
    void operator()(X509 *p) const
    {
        X509_free(p);
    }
};
struct Free_bignum {
    // Frees a big number.
    void operator()(BIGNUM *p) const
    {
        BN_free(p);
    }
};
struct Close_file {
    // Closes a stdio file.
    void operator()(FILE *p) const
    {
        std::fclose(p);
    }
};
using Key_ptr = std::unique_ptr<EVP_PKEY, Free_key>;
using Cert_ptr = std::unique_ptr<X509, Free_cert>;
using Bignum_ptr = std::unique_ptr<BIGNUM, Free_bignum>;
using File_ptr = std::unique_ptr<FILE, Close_file>;

// Whether `name` is an IPv4 or IPv6 address written as text.
bool
is_ip_address(const std::string &name)
{
    unsigned char bytes[sizeof(in6_addr)];
    return inet_pton(AF_INET, name.c_str(), bytes) == 1 ||
        inet_pton(AF_INET6, name.c_str(), bytes) == 1;
}

// Whether `name` is a host name a certificate may carry: letters, digits,
// '-' and '.', 1 to 253 characters, no empty label.
bool
is_host_name(const std::string &name)
{
    if (name.empty() || name.size() > 253 || name.front() == '.' ||
        name.back() == '.' || name.find("..") != std::string::npos) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '.';
    });
}

// Adds 1 X.509 v3 extension, written as OpenSSL's configuration text, to
// a certificate that is its own issuer. Throws when OpenSSL refuses it.
void
add_extension(X509 *cert, int nid, const std::string &value)
{
    X509V3_CTX ctx;
    X509V3_set_ctx_nodb(&ctx);
    X509V3_set_ctx(&ctx, cert, cert, nullptr, nullptr, 0);
    X509_EXTENSION *ext = X509V3_EXT_conf_nid(nullptr, &ctx, nid,
        value.c_str());
    if (ext == nullptr) {
        throw std::runtime_error("cannot make the certificate extension '" +
            value + "'");
    }
    const int added = X509_add_ext(cert, ext, -1);
    X509_EXTENSION_free(ext);
    if (added != 1) {
        throw std::runtime_error("cannot add a certificate extension");
    }
}

// Reads the PEM certificate at `path`. Throws when it cannot.
Cert_ptr
read_certificate(const std::string &path)
{
    File_ptr file(std::fopen(path.c_str(), "r"));
    if (!file) {
        throw std::runtime_error("cannot open the certificate " + path);
    }
    Cert_ptr cert(PEM_read_X509(file.get(), nullptr, nullptr, nullptr));
    if (!cert) {
        throw std::runtime_error(path + " is not a PEM certificate");
    }
    return cert;
}

// Writes `key` as a PEM private key to a new file at `path`, readable by
// its owner only. Throws when the file exists or cannot be written.
void
write_key(const std::string &path, EVP_PKEY *key)
{
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) {
        throw std::runtime_error("cannot make the key file " + path);
    }
    File_ptr file(::fdopen(fd, "w"));
    if (!file) {
        ::close(fd);
        throw std::runtime_error("cannot write the key file " + path);
    }
    if (PEM_write_PrivateKey(file.get(), key, nullptr, nullptr, 0, nullptr,
            nullptr) != 1) {
        throw std::runtime_error("cannot write the key file " + path);
    }
}

// Writes `cert` as a PEM certificate to `path`, replacing any file there.
// Throws when it cannot.
void
write_certificate(const std::string &path, X509 *cert)
{
    File_ptr file(std::fopen(path.c_str(), "w"));
    if (!file || PEM_write_X509(file.get(), cert) != 1) {
        throw std::runtime_error("cannot write the certificate " + path);
    }
}

// Makes a key and a self-signed certificate for `names` valid `days` days,
// and writes them. Throws when any step fails.
void
make_certificate(const Tls_files &files,
    const std::vector<std::string> &names, int days)
{
    Key_ptr key(EVP_EC_gen("P-256"));
    if (!key) {
        throw std::runtime_error("cannot make an EC P-256 key");
    }
    Cert_ptr cert(X509_new());
    if (!cert || X509_set_version(cert.get(), 2) != 1) {
        throw std::runtime_error("cannot make a certificate");
    }
    // A random positive serial of 127 bits, as RFC 5280 asks for a serial
    // unique to its issuer and at most 20 octets.
    Bignum_ptr serial(BN_new());
    if (!serial || BN_rand(serial.get(), 127, BN_RAND_TOP_ANY,
            BN_RAND_BOTTOM_ANY) != 1 ||
        BN_to_ASN1_INTEGER(serial.get(),
            X509_get_serialNumber(cert.get())) == nullptr) {
        throw std::runtime_error("cannot give the certificate a serial");
    }
    X509_gmtime_adj(X509_getm_notBefore(cert.get()), 0);
    X509_gmtime_adj(X509_getm_notAfter(cert.get()),
        static_cast<long>(days) * 86400L);
    X509_set_pubkey(cert.get(), key.get());
    X509_NAME *subject = X509_get_subject_name(cert.get());
    X509_NAME_add_entry_by_txt(subject, "O", MBSTRING_ASC,
        reinterpret_cast<const unsigned char *>("Objectica"), -1, -1, 0);
    X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_ASC,
        reinterpret_cast<const unsigned char *>(names.front().c_str()), -1,
        -1, 0);
    X509_set_issuer_name(cert.get(), subject);
    std::string alt;
    for (const std::string &name : names) {
        alt += (alt.empty() ? "" : ",") +
            std::string(is_ip_address(name) ? "IP:" : "DNS:") + name;
    }
    add_extension(cert.get(), NID_basic_constraints, "critical,CA:FALSE");
    add_extension(cert.get(), NID_key_usage, "critical,digitalSignature");
    add_extension(cert.get(), NID_ext_key_usage, "serverAuth");
    add_extension(cert.get(), NID_subject_key_identifier, "hash");
    add_extension(cert.get(), NID_subject_alt_name, alt);
    if (X509_sign(cert.get(), key.get(), EVP_sha256()) <= 0) {
        throw std::runtime_error("cannot sign the certificate");
    }
    write_key(files.key, key.get());
    write_certificate(files.cert, cert.get());
}

}  // namespace

// Finds the pair in `folder`, or makes it.
Certificate_state
ensure_certificate(const std::string &folder,
    const std::vector<std::string> &names, int days)
{
    Certificate_state out;
    out.files.cert = folder + "/objectica-cert.pem";
    out.files.key = folder + "/objectica-key.pem";
    std::error_code ec;
    const bool have_cert =
        std::filesystem::is_regular_file(out.files.cert, ec);
    const bool have_key = std::filesystem::is_regular_file(out.files.key, ec);
    if (!have_cert || !have_key) {
        if (have_key) {
            throw std::runtime_error(out.files.key + " is there without its "
                "certificate; move it away to have a new pair made");
        }
        if (names.empty()) {
            throw std::runtime_error("a certificate needs at least 1 name");
        }
        for (const std::string &name : names) {
            if (!is_ip_address(name) && !is_host_name(name)) {
                throw std::runtime_error("'" + name + "' is neither an "
                    "address nor a host name");
            }
        }
        if (days < 1) {
            throw std::runtime_error("a certificate is valid 1 day or more");
        }
        std::filesystem::create_directories(folder, ec);
        if (ec) {
            throw std::runtime_error("cannot make " + folder + ": " +
                ec.message());
        }
        make_certificate(out.files, names, days);
        out.made = true;
    }
    out.names = certificate_names(out.files.cert);
    out.fingerprint = certificate_fingerprint(out.files.cert);
    return out;
}

// SHA-256 over the certificate's DER bytes, as browsers show it.
std::string
certificate_fingerprint(const std::string &cert_path)
{
    const Cert_ptr cert = read_certificate(cert_path);
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    if (X509_digest(cert.get(), EVP_sha256(), digest, &length) != 1) {
        throw std::runtime_error("cannot take the fingerprint of " +
            cert_path);
    }
    std::string out;
    char pair[4];
    for (unsigned int i = 0; i < length; ++i) {
        std::snprintf(pair, sizeof pair, "%02X", digest[i]);
        out += (i == 0 ? "" : ":") + std::string(pair);
    }
    return out;
}

// The DNS and IP entries of the subject alternative name.
std::vector<std::string>
certificate_names(const std::string &cert_path)
{
    const Cert_ptr cert = read_certificate(cert_path);
    std::vector<std::string> out;
    GENERAL_NAMES *alt = static_cast<GENERAL_NAMES *>(X509_get_ext_d2i(
        cert.get(), NID_subject_alt_name, nullptr, nullptr));
    if (alt == nullptr) {
        return out;
    }
    for (int i = 0; i < sk_GENERAL_NAME_num(alt); ++i) {
        const GENERAL_NAME *name = sk_GENERAL_NAME_value(alt, i);
        if (name->type == GEN_DNS) {
            const ASN1_STRING *text = name->d.dNSName;
            out.emplace_back(
                reinterpret_cast<const char *>(ASN1_STRING_get0_data(text)),
                static_cast<std::size_t>(ASN1_STRING_length(text)));
        } else if (name->type == GEN_IPADD) {
            const ASN1_OCTET_STRING *bytes = name->d.iPAddress;
            char text[INET6_ADDRSTRLEN] = {0};
            const int length = ASN1_STRING_length(bytes);
            const int family = length == 4 ? AF_INET :
                length == 16 ? AF_INET6 : 0;
            if (family != 0 && inet_ntop(family,
                    ASN1_STRING_get0_data(bytes), text, sizeof text)) {
                out.emplace_back(text);
            }
        }
    }
    GENERAL_NAMES_free(alt);
    return out;
}

// "0.0.0.0" or "::".
bool
is_wildcard_address(const std::string &address)
{
    return address == "0.0.0.0" || address == "::";
}

// The host name, its ".local" form, then the bound address or every
// interface's.
std::vector<std::string>
machine_names(const std::string &bind_address)
{
    std::vector<std::string> out;
    const auto add = [&out](const std::string &name) {
        if (!name.empty() &&
            std::find(out.begin(), out.end(), name) == out.end()) {
            out.push_back(name);
        }
    };
    char host[256] = {0};
    if (gethostname(host, sizeof host - 1) == 0 && is_host_name(host)) {
        add(host);
        if (std::string(host).find('.') == std::string::npos) {
            add(std::string(host) + ".local");
        }
    }
    if (!is_wildcard_address(bind_address)) {
        add(bind_address);
        return out;
    }
    ifaddrs *list = nullptr;
    if (getifaddrs(&list) != 0) {
        return out;
    }
    for (const ifaddrs *at = list; at != nullptr; at = at->ifa_next) {
        if (at->ifa_addr == nullptr || (at->ifa_flags & IFF_LOOPBACK) != 0 ||
            (at->ifa_flags & IFF_UP) == 0) {
            continue;
        }
        char text[INET6_ADDRSTRLEN] = {0};
        // "::" listens on IPv4 too unless the system says otherwise, so
        // it takes both families' addresses.
        if (at->ifa_addr->sa_family == AF_INET) {
            const auto *in = reinterpret_cast<const sockaddr_in *>(
                at->ifa_addr);
            if (inet_ntop(AF_INET, &in->sin_addr, text, sizeof text)) {
                add(text);
            }
        } else if (at->ifa_addr->sa_family == AF_INET6 &&
            bind_address == "::") {
            const auto *in6 = reinterpret_cast<const sockaddr_in6 *>(
                at->ifa_addr);
            if (!IN6_IS_ADDR_LINKLOCAL(&in6->sin6_addr) &&
                inet_ntop(AF_INET6, &in6->sin6_addr, text, sizeof text)) {
                add(text);
            }
        }
    }
    freeifaddrs(list);
    return out;
}

}  // namespace objectica
