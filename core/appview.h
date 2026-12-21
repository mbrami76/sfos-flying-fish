// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-004, REQ-SEC-006, REQ-UX-001: what the application shows of the status,
// which comes from the bus as data. No Qt, so it is testable on any target.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace flyingfish {
namespace appview {

// The password as it is shown, "xxx-xxx-xxx", in a buffer that is wiped when it is not needed.
class Secret {
public:
    static const size_t kLength = 11;

    Secret() : m_length(0) { clear(); }
    ~Secret() { clear(); }

    // Takes UTF-16 code units; anything that is not a password leaves the holder empty.
    bool set(const uint16_t *text, size_t length);
    void clear();
    bool empty() const { return !m_length; }
    size_t length() const { return m_length; }
    char at(size_t i) const { return i < m_length ? m_text[i] : '\0'; }

private:
    Secret(const Secret &);
    Secret &operator=(const Secret &);

    char m_text[kLength];
    size_t m_length;
};

// Why the server is stopped, as far as it is worth telling the user.
enum StopText { StopSilent = 0, StopTooManyFailures = 1, StopShutdown = 2, StopOther = 3, StopOwnerGone = 4 };
StopText stopText(const std::string &reason);

// The address in its canonical form; empty when the text is not an IP address.
std::string addressText(const std::string &text);

// What to type on the PC: the valid addresses in the order given, each once, at most three.
std::vector<std::string> urls(const std::vector<std::string> &addresses);

// Both take the full fingerprint, 32 pairs of hexadecimal digits with colons, and give an empty
// text for anything else. The short form is the first and the last four bytes.
std::string shortFingerprint(const std::string &fingerprint);
std::string groupedFingerprint(const std::string &fingerprint);

// What to do with the notification when the status changes.
class Notices {
public:
    enum Event { None, Connected, Disconnected, Close };

    Notices() : m_connected(false), m_posted(false) {}
    Event update(bool running, bool connected, const std::string &peer);

private:
    bool m_connected;
    bool m_posted;
    std::string m_peer;
};

} // namespace appview
} // namespace flyingfish
