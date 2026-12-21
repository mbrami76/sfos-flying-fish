// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006, REQ-CONN-001, REQ-CONN-002: the settings, from a small file of key=value lines
// or the command line. Unknown keys are refused.
#pragma once

#include <string>
#include <sys/types.h>
#include <vector>

struct Settings {
    std::vector<std::string> interfaces;
    std::string webDir;
    std::string certDir;   // private: key and certificate
    std::string publicDir; // the fingerprint for the application to show
    std::string linkSocket;
    uid_t helperUid;
    gid_t helperGid;

    Settings();
    // Returns an empty string, or what is wrong.
    std::string read(int argc, char **argv);

private:
    std::string set(const std::string &key, const std::string &value);
};
