// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/db_settings.cpp
// Purpose:       From the observatory file's database section to what a
//                connection needs, with the password found outside it.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "db_settings.hpp"

#include <fstream>
#include <stdexcept>

#include <sys/stat.h>

namespace objectica {

// Reads the password from a file only its owner can reach.
std::string
read_password_file(const std::string &path)
{
    struct stat info;
    if (stat(path.c_str(), &info) != 0) {
        throw std::runtime_error(
            "database: cannot read the password file " + path);
    }
    if ((info.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        throw std::runtime_error("database: the password file " + path +
            " can be reached by others; make it yours alone (chmod 600)");
    }
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error(
            "database: cannot read the password file " + path);
    }
    std::string line;
    std::getline(in, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
        line.pop_back();
    }
    return line;
}

// Builds the connection's settings; the environment's password wins.
Db_config
db_config_from(const Database_config &section, const char *env_password)
{
    Db_config config;
    config.host = section.host;
    config.port = section.port;
    config.socket = section.socket;
    if (!section.name.empty()) {
        config.database = section.name;
    }
    config.user = section.user;
    if (env_password != nullptr) {
        config.password = env_password;
    } else if (!section.password_file.empty()) {
        config.password = read_password_file(section.password_file);
    }
    return config;
}

}  // namespace objectica
