// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-004, REQ-SEC-006, REQ-UX-001
#include "appview.h"

#include "auth.h"
#include "netaddress.h"
#include "service.h"

namespace flyingfish {
namespace appview {

namespace {

const size_t kMaxUrls = 3;
const char kPort[] = "8443";

} // namespace

bool Secret::set(const uint16_t *text, size_t length)
{
    clear();
    if (!text || length != kLength) return false;
    for (size_t i = 0; i < kLength; ++i) {
        const uint16_t c = text[i];
        const bool good = i % 4 == 3 ? c == '-' : (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!good) return false;
    }
    for (size_t i = 0; i < kLength; ++i) m_text[i] = char(text[i]);
    m_length = kLength;
    return true;
}

void Secret::clear()
{
    auth::wipe(m_text, sizeof m_text);
    m_length = 0;
}

StopText stopText(const std::string &reason)
{
    if (reason.empty() || reason == "none" || reason == "requested") return StopSilent;
    if (reason == "too-many-failures") return StopTooManyFailures;
    if (reason == "shutting-down") return StopShutdown;
    if (reason == "owner-gone") return StopOwnerGone;
    return StopOther;
}

std::string addressText(const std::string &text)
{
    net::NetAddress address;
    // The longest form of an IPv6 address; also keeps a huge value away from the parser.
    if (text.size() > 45 || text.find('\0') != std::string::npos || !net::NetAddress::parse(text, &address))
        return std::string();
    return address.text();
}

std::vector<std::string> urls(const std::vector<std::string> &addresses)
{
    std::vector<std::string> seen, out;
    for (size_t i = 0; i < addresses.size() && seen.size() < 64 && out.size() < kMaxUrls; ++i) {
        const std::string address = addressText(addresses[i]);
        if (address.empty()) continue;
        bool again = false;
        for (size_t k = 0; k < seen.size(); ++k) again = again || seen[k] == address;
        if (again) continue;
        seen.push_back(address);
        const bool v6 = address.find(':') != std::string::npos;
        out.push_back("https://" + (v6 ? "[" + address + "]" : address) + ":" + kPort);
    }
    return out;
}

std::string shortFingerprint(const std::string &fingerprint)
{
    const std::string full = service::fingerprintFrom(fingerprint);
    if (full.empty()) return full;
    // Four bytes are eleven characters.
    return full.substr(0, 11) + " ... " + full.substr(full.size() - 11);
}

std::string groupedFingerprint(const std::string &fingerprint)
{
    std::string full = service::fingerprintFrom(fingerprint);
    // Eight bytes on a line: the colon after each of them becomes the line end.
    for (size_t i = 23; i < full.size(); i += 24) full[i] = '\n';
    return full;
}

Notices::Event Notices::update(bool running, bool connected, const std::string &peer)
{
    if (!running) {
        m_connected = false;
        m_peer.clear();
        if (!m_posted) return None;
        m_posted = false;
        return Close;
    }
    const bool was = m_connected;
    const bool other = connected && was && peer != m_peer;
    m_connected = connected;
    m_peer = connected ? peer : std::string();
    if (connected && (!was || other)) {
        m_posted = true;
        return Connected;
    }
    return !connected && was ? Disconnected : None;
}

} // namespace appview
} // namespace flyingfish
