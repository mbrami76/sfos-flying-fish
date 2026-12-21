// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003
#include "service.h"

#include <algorithm>

namespace flyingfish {
namespace service {

void IdleExit::setRunning(bool running, uint64_t now)
{
    if (running == m_running) return;
    m_running = running;
    if (!running) m_since = now;
}

uint64_t IdleExit::deadline() const
{
    return m_running ? 0 : m_since + uint64_t(kIdleExitSeconds) * 1000;
}

bool RunOwner::left(const std::string &name)
{
    if (!is(name)) return false;
    m_name.clear();
    return true;
}

bool callerAllowed(long long callerUid, uint32_t ownUid)
{
    return callerUid >= 0 && callerUid == static_cast<long long>(ownUid);
}

bool onlyGroups(const std::vector<uint32_t> &groups, uint32_t effective, uint32_t wanted)
{
    for (size_t i = 0; i < groups.size(); ++i)
        if (groups[i] != effective && groups[i] != wanted) return false;
    return true;
}

Status makeStatus(const ServerState &state, const std::vector<std::string> &addresses,
                  const std::string &fingerprintFile, const std::string &version)
{
    static const char *const reasons[] = {"none", "requested", "too-many-failures", "shutting-down", "owner-gone"};
    Status s;
    s.running = state.running;
    s.password = state.running ? state.password : std::string();
    s.addresses = addresses;
    s.fingerprint = fingerprintFrom(fingerprintFile);
    s.connected = state.running && state.connected;
    s.peer = s.connected ? state.peer : std::string();
    s.textMode = state.asciiMode ? "ascii" : "unicode";
    s.forceAscii = state.forceAscii;
    s.stopReason = state.stopReason >= 0 && state.stopReason < 5 ? reasons[state.stopReason] : "none";
    s.version = version;
    return s;
}

std::string fingerprintFrom(const std::string &file)
{
    const size_t kLength = 32 * 3 - 1;
    std::string text = file;
    if (!text.empty() && text[text.size() - 1] == '\n') text.erase(text.size() - 1);
    if (text.size() != kLength) return std::string();
    for (size_t i = 0; i < kLength; ++i) {
        const char c = text[i];
        const bool good = i % 3 == 2 ? c == ':' : (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
        if (!good) return std::string();
    }
    return text;
}

bool statusAddress(const net::NetAddress &address, const std::string &interface, bool up,
                   const std::vector<std::string> &interfaces)
{
    if (!up || address.isLoopback() || address.isUnspecified()) return false;
    // A link-local IPv6 address cannot be typed into a browser without the interface's name.
    if (address.v6 && address.bytes[0] == 0xFE && (address.bytes[1] & 0xC0) == 0x80) return false;
    return std::find(interfaces.begin(), interfaces.end(), interface) != interfaces.end();
}

std::vector<std::string> statusAddresses(const std::vector<InterfaceAddress> &found,
                                         const std::vector<std::string> &interfaces)
{
    std::vector<std::string> out;
    for (size_t w = 0; w < interfaces.size(); ++w)
        for (size_t i = 0; i < found.size(); ++i)
            if (found[i].interface == interfaces[w]
                && statusAddress(found[i].address, found[i].interface, found[i].up, interfaces))
                out.push_back(found[i].address.text());
    return out;
}

} // namespace service
} // namespace flyingfish
