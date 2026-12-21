// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006
#include "settings.h"

#include <cstdlib>
#include <fstream>
#include <grp.h>
#include <pwd.h>

namespace {

// The account of the network part.
const char kNetAccount[] = "phonemirror";

bool toId(const std::string &text, unsigned long *out)
{
    if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos)
        return false;
    *out = std::strtoul(text.c_str(), 0, 10);
    return true;
}

} // namespace

Settings::Settings()
    : startNow(false), publicDir("/var/lib/sfos-flying-fish-net/public"), uinputGroup("net_bt_admin")
{
    interfaces.push_back("usb0");
    interfaces.push_back("wlan0");
    link.path = "/run/sfos-flying-fish/link.sock";
    link.group = gid_t(-1);
    // Without the account no peer matches.
    link.netUid = uid_t(-1);
    link.netGid = gid_t(-1);
    if (const passwd *net = getpwnam(kNetAccount)) {
        link.netUid = net->pw_uid;
        link.netGid = net->pw_gid;
    }
}

std::string Settings::set(const std::string &key, const std::string &value)
{
    const std::string bad = "bad value for " + key;
    unsigned long id = 0;
    if (value.empty()) return bad;
    if (key == "link-socket") {
        link.path = value;
    } else if (key == "link-group") {
        if (toId(value, &id)) link.group = gid_t(id);
        else if (const group *g = getgrnam(value.c_str())) link.group = g->gr_gid;
        else return bad;
    } else if (key == "public-dir") {
        publicDir = value;
    } else if (key == "uinput-group") {
        uinputGroup = value;
    } else if (key == "interfaces") {
        interfaces.clear();
        for (size_t at = 0; at <= value.size();) {
            size_t comma = value.find(',', at);
            if (comma == std::string::npos) comma = value.size();
            if (comma == at) return bad;
            interfaces.push_back(value.substr(at, comma - at));
            at = comma + 1;
        }
    } else if (key == "net-uid") {
        if (!toId(value, &id)) return bad;
        link.netUid = uid_t(id);
    } else if (key == "net-gid") {
        if (!toId(value, &id)) return bad;
        link.netGid = gid_t(id);
    } else {
        return "unknown setting " + key;
    }
    return std::string();
}

std::string Settings::read(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        if (option == "--start-now") {
            startNow = true;
            continue;
        }
        if (option.compare(0, 2, "--") != 0 || i + 1 >= argc) return "usage: --key value";
        const std::string key = option.substr(2);
        const std::string value = argv[++i];
        if (key != "config") {
            const std::string error = set(key, value);
            if (!error.empty()) return error;
            continue;
        }
        std::ifstream file(value.c_str());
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
