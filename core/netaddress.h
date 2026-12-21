// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006: an IPv4 or IPv6 address as a value.
#pragma once

#include <cstdint>
#include <string>

namespace flyingfish {
namespace net {

struct NetAddress {
    bool v6;
    uint8_t bytes[16];

    NetAddress();
    static NetAddress fromBytes(bool v6, const void *bytes);
    static bool parse(const std::string &text, NetAddress *out);

    std::string text() const; // never with a zone id
    bool isLoopback() const;  // also an IPv4 loopback address mapped into IPv6
    bool isUnspecified() const;
    bool operator==(const NetAddress &other) const;
};

} // namespace net
} // namespace flyingfish
