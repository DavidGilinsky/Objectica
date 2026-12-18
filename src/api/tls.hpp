// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/tls.hpp
// Purpose:       What the review server needs to answer other machines:
//                a self-signed certificate made on first use, its
//                fingerprint and names, and the names and addresses this
//                machine is reached by.
// Created:       2026-12-18
// Last Modified: 2026-12-18
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// David's decision of 2026-12-18: the review pages may be reached from the
// LAN, over HTTPS with a self-signed certificate (as NightWatcher2 does),
// and from any address but this machine's own every page needs a login.
// This file makes and reads the certificate through OpenSSL; it is built
// only when OBJ_WITH_TLS is on.
//
// The certificate is self-signed, so a browser warns about it once; the
// SHA-256 fingerprint `objectica serve` prints is what to compare with the
// one the browser shows before accepting it. The private key is written
// readable by its owner only.

#pragma once

#include <string>
#include <vector>

namespace objectica {

// A certificate and its private key, as PEM files.
struct Tls_files {
    std::string cert;
    std::string key;
};

// What ensure_certificate found or made.
struct Certificate_state {
    Tls_files files;
    // True when this call made the pair; false when it was there already.
    bool made = false;
    // The names and addresses the certificate is for (its subject
    // alternative names), and its SHA-256 fingerprint as 32 pairs of hex
    // digits joined by ':'.
    std::vector<std::string> names;
    std::string fingerprint;
};

// The certificate `<folder>/objectica-cert.pem` and key
// `<folder>/objectica-key.pem`. When either is missing, makes both: an
// EC P-256 key, and a self-signed X.509 v3 certificate for `names` (each
// an IP address or a host name), valid `days` days from now, for a TLS
// server only. The folder is made if needed; the key file is made with
// mode 0600 and never replaced. Throws std::runtime_error when the files
// cannot be made or read, or when `names` is empty or a name is not a
// usable host name or address.
Certificate_state ensure_certificate(const std::string &folder,
    const std::vector<std::string> &names, int days = 825);

// The SHA-256 fingerprint of the PEM certificate at `cert_path`, as 32
// pairs of upper-case hex digits joined by ':' (the form browsers show).
// Throws std::runtime_error when the file cannot be read as one.
std::string certificate_fingerprint(const std::string &cert_path);

// The subject alternative names of the PEM certificate at `cert_path`:
// host names as written and IP addresses in their usual text form.
// Throws std::runtime_error when the file cannot be read as one.
std::vector<std::string> certificate_names(const std::string &cert_path);

// Whether `address` is the wildcard address that listens on every
// interface: "0.0.0.0" or "::".
bool is_wildcard_address(const std::string &address);

// The names a browser on the LAN may use for this machine when the server
// listens on `bind_address`: the host name (and, when it has no dot, the
// same with ".local", the name mDNS gives it), then the bound address, or
// for a wildcard address every address of every interface except the
// loopback and IPv6 link-local ones (IPv4 only for "0.0.0.0", both
// families for "::"). Loopback names are not included;
// the server always accepts those. Nothing is looked up on the network.
std::vector<std::string> machine_names(const std::string &bind_address);

}  // namespace objectica
