// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006
#include "netaddress.h"

#include <arpa/inet.h>
#include <cstring>

namespace flyingfish {
namespace net {

NetAddress::NetAddress() : v6(false)
{
    std::memset(bytes, 0, sizeof bytes);
}

NetAddress NetAddress::fromBytes(bool v6, const void *data)
{
    NetAddress a;
    a.v6 = v6;
    std::memcpy(a.bytes, data, v6 ? 16 : 4);
    return a;
}

bool NetAddress::parse(const std::string &text, NetAddress *out)
{
    if (text.find('\0') != std::string::npos) return false;
    NetAddress a;
    a.v6 = text.find(':') != std::string::npos;
    if (inet_pton(a.v6 ? AF_INET6 : AF_INET, text.c_str(), a.bytes) != 1) return false;
    *out = a;
    return true;
}

std::string NetAddress::text() const
{
    char buffer[INET6_ADDRSTRLEN] = "";
    inet_ntop(v6 ? AF_INET6 : AF_INET, bytes, buffer, sizeof buffer);
    return buffer;
}

bool NetAddress::isLoopback() const
{
    if (!v6) return bytes[0] == 127;
    static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    if (std::memcmp(bytes, mapped, 12) == 0) return bytes[12] == 127;
    for (int i = 0; i < 15; ++i)
        if (bytes[i]) return false;
    return bytes[15] == 1;
}

bool NetAddress::isUnspecified() const
{
    for (int i = 0; i < (v6 ? 16 : 4); ++i)
        if (bytes[i]) return false;
    return true;
}

bool NetAddress::operator==(const NetAddress &o) const
{
    return v6 == o.v6 && std::memcmp(bytes, o.bytes, v6 ? 16 : 4) == 0;
}

} // namespace net
} // namespace flyingfish
