// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003: the rules of the privileged
// part as a system service. No Qt, no bus and no clock of its own.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "netaddress.h"

namespace flyingfish {
namespace service {

// A stopped server with no caller for this long ends the process.
const unsigned kIdleExitSeconds = 60;

class IdleExit {
public:
    explicit IdleExit(uint64_t now) : m_running(false), m_since(now) {}

    // The server runs or not; the wait starts when it stops.
    void setRunning(bool running, uint64_t now);
    // A call of the application arrived: the wait starts again.
    void called(uint64_t now) { m_since = now; }
    // When to end, in milliseconds; 0 while the server runs.
    uint64_t deadline() const;
    bool due(uint64_t now) const { return deadline() && now >= deadline(); }

private:
    bool m_running;
    uint64_t m_since;
};

// The caller that began the run, by its unique bus name: the server runs only while it is there.
// A unique name is never given out twice by one bus, so a name that is found present after it was
// watched is the caller itself, and one that left cannot come back as somebody else.
class RunOwner {
public:
    // A Start succeeded. Only the call that began the run takes it; a later one changes nothing.
    void started(const std::string &caller, bool wasRunning) { if (!wasRunning) m_name = caller; }
    // A name left the bus. True when the run has to stop for it.
    bool left(const std::string &name);
    void stopped() { m_name.clear(); }
    bool is(const std::string &caller) const { return !m_name.empty() && caller == m_name; }
    const std::string &name() const { return m_name; }

private:
    std::string m_name;
};

// Only the user the service runs as may call. A negative value is an unknown caller.
bool callerAllowed(long long callerUid, uint32_t ownUid);

// True when no group but the effective one and the one wanted is in the list.
bool onlyGroups(const std::vector<uint32_t> &groups, uint32_t effective, uint32_t wanted);

struct ServerState {
    bool running;
    std::string password;
    bool connected;
    std::string peer;
    bool asciiMode;
    bool forceAscii;
    int stopReason; // control::StopReason
};

// What GetStatus answers.
struct Status {
    bool running;
    std::string password;
    std::vector<std::string> addresses;
    std::string fingerprint;
    bool connected;
    std::string peer;
    std::string textMode;
    bool forceAscii;
    std::string stopReason;
    std::string version;
};

// The password only while the server runs, the peer only while connected.
Status makeStatus(const ServerState &state, const std::vector<std::string> &addresses,
                  const std::string &fingerprintFile, const std::string &version);

// The SHA-256 fingerprint as the network part writes it; empty for anything else.
std::string fingerprintFrom(const std::string &file);

// Whether an address of an interface is one a browser can reach the phone at.
bool statusAddress(const net::NetAddress &address, const std::string &interface, bool up,
                   const std::vector<std::string> &interfaces);

struct InterfaceAddress {
    net::NetAddress address;
    std::string interface;
    bool up;
};

// The addresses to report, in the order of the wanted interfaces (USB before Wi-Fi): the
// application has no network in its sandbox and cannot tell them apart (REQ-UX-001).
std::vector<std::string> statusAddresses(const std::vector<InterfaceAddress> &found,
                                         const std::vector<std::string> &interfaces);

} // namespace service
} // namespace flyingfish
