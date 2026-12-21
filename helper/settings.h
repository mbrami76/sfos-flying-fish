// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006: the settings of the privileged part, from a small file of key=value lines or the
// command line. Unknown keys are refused.
#pragma once

#include <string>
#include <vector>

#include "link.h"

struct Settings {
    flyingfish::Link::Config link;
    bool startNow;
    std::vector<std::string> interfaces; // whose addresses the status shows
    std::string publicDir;               // where the network part writes the fingerprint
    std::string uinputGroup;             // the one extra group the process keeps // for tests only: never part of a service definition

    Settings();
    // Returns an empty string, or what is wrong.
    std::string read(int argc, char **argv);

private:
    std::string set(const std::string &key, const std::string &value);
};
