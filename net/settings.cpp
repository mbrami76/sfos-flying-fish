// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006, REQ-CONN-001, REQ-CONN-002
#include "settings.h"

#include <cstdlib>
#include <fstream>
#include <grp.h>

Settings::Settings()
    : webDir("/usr/share/sfos-flying-fish/web"),
      certDir("/var/lib/sfos-flying-fish-net/tls"),
      publicDir("/var/lib/sfos-flying-fish-net/public"),
      linkSocket("/run/sfos-flying-fish/link.sock"),
      helperUid(100000), helperGid(gid_t(-1))
{
    // The group number is that of the system; without the group no peer matches.
    if (const group *privileged = getgrnam("privileged")) helperGid = privileged->gr_gid;
    interfaces.push_back("usb0");
    interfaces.push_back("wlan0");
}

static bool toId(const std::string &text, unsigned long *out)
{
    if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos)
        return false;
    *out = std::strtoul(text.c_str(), 0, 10);
    return true;
}

std::string Settings::set(const std::string &key, const std::string &value)
{
    const std::string bad = "bad value for " + key;
    unsigned long id = 0;
    if (key == "interfaces") {
        interfaces.clear();
        for (size_t at = 0; at <= value.size();) {
            size_t comma = value.find(',', at);
            if (comma == std::string::npos) comma = value.size();
            if (comma == at) return bad;
            interfaces.push_back(value.substr(at, comma - at));
            at = comma + 1;
        }
    } else if (value.empty()) {
        return bad;
    } else if (key == "web-dir") {
        webDir = value;
    } else if (key == "cert-dir") {
        certDir = value;
    } else if (key == "public-dir") {
        publicDir = value;
    } else if (key == "link-socket") {
        linkSocket = value;
    } else if (key == "helper-uid") {
        if (!toId(value, &id)) return bad;
        helperUid = uid_t(id);
    } else if (key == "helper-gid") {
        if (!toId(value, &id)) return bad;
        helperGid = gid_t(id);
    } else {
        return "unknown setting " + key;
    }
    return std::string();
}

std::string Settings::read(int argc, char **argv)
{
    for (int i = 1; i < argc; i += 2) {
        const std::string option = argv[i];
        if (option.compare(0, 2, "--") != 0 || i + 1 >= argc) return "usage: --key value";
        const std::string key = option.substr(2);
        if (key != "config") {
            const std::string error = set(key, argv[i + 1]);
            if (!error.empty()) return error;
            continue;
        }
        std::ifstream file(argv[i + 1]);
        if (!file) return "cannot read the settings file";
        for (std::string line; std::getline(file, line);) {
            if (line.empty() || line[0] == '#') continue;
            const size_t equals = line.find('=');
            if (equals == std::string::npos) return "settings line without =";
            const std::string error = set(line.substr(0, equals), line.substr(equals + 1));
            if (!error.empty()) return error;
        }
    }
    return std::string();
}
