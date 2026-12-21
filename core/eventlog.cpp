// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006
#include "eventlog.h"

#include <cstring>

#include "protocol.h"

namespace flyingfish {
namespace protocol {

namespace {

struct EventInfo {
    const char *name;
    bool peer;
    const char *first;  // label of the first number, or null
    const char *second; // label of the second number, or null
};

const EventInfo *info(LogEvent e)
{
    static const EventInfo table[] = {
        {"server-started", false, 0, 0},
        {"server-stopped", false, "reason", 0},
        {"client-connected", true, "flags", 0},
        {"client-gone", true, 0, 0},
        {"auth-ok", false, 0, 0},
        {"auth-wrong-password", false, 0, 0},
        {"auth-rate-limited", false, "wait_s", 0},
        {"auth-busy", false, 0, 0},
        {"auth-bad-version", false, "version", 0},
        {"auth-timeout", false, 0, 0},
        {"protocol-error", false, "error", "type"},
        {"record-rejected", false, "length", 0},
        {"input-rate-exceeded", false, "messages", 0},
        {"text-mode-changed", false, "mode", "reason"},
        {"text-rejected", false, "chars", 0},
        {"frame-sent", false, "number", "bytes"},
        {"capture-started", false, "width", "height"},
        {"capture-stopped", false, 0, 0},
        {"capture-refused", false, "reason", 0},
        {"capture-failed", false, "reason", 0},
        {"input-started", false, "width", "height"},
        {"input-stopped", false, 0, 0},
        {"input-refused", false, "reason", 0},
        {"input-failed", false, "reason", 0},
        {"layout-refused", false, "reason", 0},
        {"text-refused", false, "reason", 0},
        {"connection-refused", true, "reason", 0},
        {"tls-failed", true, 0, 0},
        {"listen-added", true, "port", 0},
        {"listen-removed", true, "port", 0},
        {"link-up", false, 0, 0},
        {"link-down", false, 0, 0},
        {"session-failed", false, "module", "reason"},
        {"control-call", false, "method", 0},
        {"call-refused", false, "reason", 0},
        {"privileges-failed", false, "step", 0},
        {"status-started", false, 0, 0},
        {"status-stopped", false, 0, 0},
    };
    const unsigned i = unsigned(e);
    return i < sizeof table / sizeof table[0] ? &table[i] : 0;
}

// Bounded writer: always leaves room for the terminating NUL.
struct Out {
    char *p;
    size_t cap;
    size_t n;
    void str(const char *s) { while (*s && n + 1 < cap) p[n++] = *s++; }
    void number(uint32_t v)
    {
        char tmp[10];
        size_t k = 0;
        do { tmp[k++] = char('0' + v % 10); v /= 10; } while (v);
        while (k && n + 1 < cap) p[n++] = tmp[--k];
    }
};

} // namespace

bool PeerAddress::parse(const uint8_t *data, size_t size, PeerAddress *out)
{
    if (!out || !isValidPeerAddress(data, size)) return false;
    std::memcpy(out->m_text, data, size);
    out->m_text[size] = '\0';
    return true;
}

size_t formatLogLine(LogEvent event, const PeerAddress *peer, uint32_t first, uint32_t second,
                     char *out, size_t capacity)
{
    if (!out || capacity == 0) return 0;
    Out o = {out, capacity, 0};
    const EventInfo *e = info(event);
    if (!e) {
        o.str("unknown-event");
    } else {
        o.str(e->name);
        if (e->peer && peer) { o.str(" peer="); o.str(peer->text()); }
        if (e->first) { o.str(" "); o.str(e->first); o.str("="); o.number(first); }
        if (e->second) { o.str(" "); o.str(e->second); o.str("="); o.number(second); }
    }
    out[o.n] = '\0';
    return o.n;
}

} // namespace protocol
} // namespace flyingfish
