// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006: one human-readable log line per event. A line is built only from a fixed event
// name, numbers and a validated peer address; the API takes no text, so a password, typed text,
// clipboard content or a frame cannot reach the log.
#pragma once

#include <cstddef>
#include <cstdint>

namespace flyingfish {
namespace protocol {

// A peer address that passed the validation of the protocol; it is the only text the log takes.
class PeerAddress {
public:
    // Fails (returns false, leaves out untouched) for anything that is not an IPv4 or IPv6 text.
    static bool parse(const uint8_t *data, size_t size, PeerAddress *out);

    // Empty address: only for declaring a variable before parse().
    PeerAddress() { m_text[0] = '\0'; }

    const char *text() const { return m_text; }

private:
    char m_text[47];
};

// Each event has a fixed set of numbers; the comment gives them (first, second).
enum class LogEvent : uint8_t {
    ServerStarted,       // -
    ServerStopped,       // reason
    ClientConnected,     // peer; flags
    ClientGone,          // peer, when known
    AuthOk,              // -
    AuthWrongPassword,   // -
    AuthRateLimited,     // seconds to wait
    AuthBusy,            // -
    AuthBadVersion,      // version offered
    AuthTimeout,         // -
    ProtocolError,       // decode error code; message type
    RecordRejected,      // announced length
    InputRateExceeded,   // messages seen in the second
    TextModeChanged,     // mode; reason
    TextRejected,        // characters not typed
    FrameSent,           // frame number; bytes
    CaptureStarted,      // width; height
    CaptureStopped,      // -
    CaptureRefused,      // reason
    CaptureFailed,       // reason
    InputStarted,        // width; height
    InputStopped,        // -
    InputRefused,        // reason
    InputFailed,         // reason
    LayoutRefused,       // reason
    TextRefused,         // reason
    ConnectionRefused,   // peer; reason
    TlsFailed,           // peer
    ListenAdded,         // own address; port
    ListenRemoved,       // own address; port
    LinkUp,              // -
    LinkDown,            // -
    SessionFailed,       // module; reason
    ControlCall,         // method (1 start, 2 stop, 3 force ASCII)
    CallRefused,         // reason (1 caller, 2 arguments, 3 unknown method)
    PrivilegesFailed,    // step
    StatusStarted,       // -
    StatusStopped        // -
};

// Writes "name [peer=address] [label=number ...]" into out, always NUL-terminated and without
// line breaks, cut at capacity. Returns the length. The peer is used only by events that name
// one; unused numbers are ignored.
size_t formatLogLine(LogEvent event, const PeerAddress *peer, uint32_t first, uint32_t second,
                     char *out, size_t capacity);

} // namespace protocol
} // namespace flyingfish
