// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-006: what happens to a text that arrives from the browser:
// checked, queued, then pasted or typed as key presses; the change to ASCII input when a paste is
// not taken. No Qt, no device and no clock here: the caller passes the time in milliseconds.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>

#include "protocol.h"

namespace flyingfish {
namespace text {

// Texts that may wait behind the one in work.
const size_t kMaxWaiting = 8;
// A paste is taken when the clipboard is asked for at most this long after Ctrl+V.
const uint64_t kPasteWindowMs = 500;

// Why a whole text is refused; the number of the "text-refused" log line.
enum class Refusal : uint8_t {
    None = 0,
    Invalid = 1,    // empty, too long, not UTF-8 or with a control character
    QueueFull = 2,  // already kMaxWaiting texts wait
    Unavailable = 3 // no display, or the input devices are not open
};

// 1 to protocol::kMaxTextBytes bytes of well formed UTF-8 without control characters (C0, DEL
// and C1).
bool validText(const std::string &utf8);

// The plain form of what ASCII input can express: Latin letters lose their diacritics, sharp s
// and the ligatures are spelled out, typographic quotes, dashes, the ellipsis and the no-break
// space become their ASCII signs. Every other character stays as it is. The result never has more
// bytes than utf8, which must have passed validText().
std::string transliterate(const std::string &utf8);

// Copies the printable ASCII characters into ascii and returns the number of the other ones.
// utf8 must have passed validText().
size_t splitAscii(const std::string &utf8, std::string *ascii);

struct Step {
    enum Kind {
        Idle,  // nothing to do now
        Keys,  // type data as key presses; it may be empty when nothing can be typed
        Paste  // offer data on the clipboard and send Ctrl+V
    };

    Kind kind;
    std::string data;
    size_t rejected; // characters of this text that are not typed
    size_t texts;    // submitted texts joined in this one; set by next() only

    Step() : kind(Idle), rejected(0), texts(0) {}
};

// One instance per session: the change to ASCII after a refused paste is undone only when the
// user asks for it, never by itself.
class Logic {
public:
    Logic();

    // Puts a text at the end of the queue, or refuses it as a whole.
    Refusal submit(const std::string &utf8);

    // True when mode() or reason() changed.
    bool setForceAscii(bool force);
    // The user's wish to try pasting again: forgets a refused paste. A forced setting stays.
    // True when mode() or reason() changed.
    bool resetRefused();
    protocol::TextModeCode mode() const;
    protocol::TextModeReason reason() const;

    // Starts the oldest waiting text; Idle while one is in work or none waits. Keys and Paste
    // are ended by finish(), a Paste possibly by timeout() first.
    Step next();

    // Ctrl+V of the current Paste has been sent.
    void pasteSent(uint64_t now);
    // The clipboard was asked for. True when this shows that the current paste is taken;
    // requests before Ctrl+V show nothing.
    bool dataRequested(uint64_t now);
    bool pasteTaken() const { return m_state == Taken; }
    // False while the paste may still be taken. Otherwise the paste is refused: ASCII input is
    // selected and step says what remains to be typed.
    bool timeout(uint64_t now, Step *step);

    void finish();
    // Drops the current text and the waiting ones. The mode stays.
    void clear();

    bool busy() const { return m_state != Free; }
    size_t waiting() const { return m_queue.size(); }

private:
    enum State { Free, Typing, Offered, Sent, Taken };

    struct Waiting {
        std::string utf8;
        size_t texts;
    };

    Step keys(const std::string &utf8);

    std::deque<Waiting> m_queue;
    std::string m_current; // the text of a paste, until it is taken or refused
    State m_state;
    uint64_t m_sentAt;
    bool m_force;
    bool m_refused;
};

} // namespace text
} // namespace flyingfish
