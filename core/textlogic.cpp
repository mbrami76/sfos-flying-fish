// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-006
#include "textlogic.h"

namespace flyingfish {
namespace text {

bool validText(const std::string &utf8)
{
    if (utf8.empty() || utf8.size() > protocol::kMaxTextBytes) return false;
    const uint8_t *d = reinterpret_cast<const uint8_t *>(utf8.data());
    return protocol::isValidText(d, utf8.size());
}

namespace {

// U+00C0 to U+017F, one entry per code point; null where there is no plain form.
const char *const kLatin[] = {
    "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",            // C0
    0, "N", "O", "O", "O", "O", "O", 0, "O", "U", "U", "U", "U", "Y", 0, "ss",                  // D0
    "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",            // E0
    0, "n", "o", "o", "o", "o", "o", 0, "o", "u", "u", "u", "u", "y", 0, "y",                   // F0
    "A", "a", "A", "a", "A", "a", "C", "c", "C", "c", "C", "c", "C", "c", "D", "d",             // 100
    "D", "d", "E", "e", "E", "e", "E", "e", "E", "e", "E", "e", "G", "g", "G", "g",             // 110
    "G", "g", "G", "g", "H", "h", "H", "h", "I", "i", "I", "i", "I", "i", "I", "i",             // 120
    "I", 0, 0, 0, "J", "j", "K", "k", 0, "L", "l", "L", "l", "L", "l", "L",                     // 130
    "l", "L", "l", "N", "n", "N", "n", "N", "n", 0, 0, 0, "O", "o", "O", "o",                   // 140
    "O", "o", "OE", "oe", "R", "r", "R", "r", "R", "r", "S", "s", "S", "s", "S", "s",           // 150
    "S", "s", "T", "t", "T", "t", "T", "t", "U", "u", "U", "u", "U", "u", "U", "u",             // 160
    "U", "u", "U", "u", "W", "w", "Y", "y", "Y", "Z", "z", "Z", "z", "Z", "z", 0                // 170
};
static_assert(sizeof kLatin / sizeof kLatin[0] == 0x180 - 0xC0, "one entry per code point");

const char *plain(uint32_t code)
{
    if (code >= 0xC0 && code < 0x180) return kLatin[code - 0xC0];
    switch (code) {
    case 0xA0: return " ";
    case 0xAB: case 0xBB: case 0x201C: case 0x201D: case 0x201E: case 0x201F:
    case 0x2039: case 0x203A: return code == 0x2039 || code == 0x203A ? "'" : "\"";
    case 0x2018: case 0x2019: case 0x201A: case 0x201B: return "'";
    case 0x2013: case 0x2014: return "-";
    case 0x2026: return "...";
    default: return 0;
    }
}

} // namespace

std::string transliterate(const std::string &utf8)
{
    std::string out;
    out.reserve(utf8.size());
    for (size_t i = 0; i < utf8.size();) {
        const uint8_t first = static_cast<uint8_t>(utf8[i]);
        const size_t length = first < 0xC0 ? 1 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;
        uint32_t code = first & (length == 1 ? 0x7F : 0x7F >> length);
        for (size_t k = 1; k < length && i + k < utf8.size(); ++k)
            code = code << 6 | (static_cast<uint8_t>(utf8[i + k]) & 0x3F);
        const char *to = length > 1 ? plain(code) : 0;
        if (to) out += to;
        else out.append(utf8, i, length);
        i += length;
    }
    return out;
}

size_t splitAscii(const std::string &utf8, std::string *ascii)
{
    size_t others = 0;
    ascii->clear();
    for (size_t i = 0; i < utf8.size(); ++i) {
        const uint8_t c = static_cast<uint8_t>(utf8[i]);
        if (c < 0x80) ascii->push_back(char(c));
        else if ((c & 0xC0) != 0x80) ++others; // the first byte of a character
    }
    return others;
}

Logic::Logic() : m_state(Free), m_sentAt(0), m_force(false), m_refused(false) {}

Refusal Logic::submit(const std::string &utf8)
{
    if (!validText(utf8)) return Refusal::Invalid;
    // Typing sends one text per key, faster than they are injected when keys arrive bunched: a text
    // joins the last one that waits. ASCII and other texts stay apart, so that plain typing never
    // goes through the clipboard.
    if (!m_queue.empty()) {
        std::string &last = m_queue.back().utf8;
        std::string unused;
        if (last.size() + utf8.size() <= protocol::kMaxTextBytes &&
            (splitAscii(last, &unused) == 0) == (splitAscii(utf8, &unused) == 0)) {
            last += utf8;
            ++m_queue.back().texts;
            return Refusal::None;
        }
    }
    // A text that can start at once does not wait.
    if (m_queue.size() >= kMaxWaiting + (busy() ? 0 : 1)) return Refusal::QueueFull;
    m_queue.push_back({ utf8, 1 });
    return Refusal::None;
}

bool Logic::setForceAscii(bool force)
{
    const protocol::TextModeReason before = reason();
    m_force = force;
    return reason() != before;
}

bool Logic::resetRefused()
{
    const protocol::TextModeReason before = reason();
    m_refused = false;
    return reason() != before;
}

protocol::TextModeCode Logic::mode() const
{
    return reason() == protocol::ReasonNone ? protocol::TextUnicode : protocol::TextAscii;
}

protocol::TextModeReason Logic::reason() const
{
    if (m_force) return protocol::ReasonSetting;
    return m_refused ? protocol::ReasonPasteRefused : protocol::ReasonNone;
}

Step Logic::keys(const std::string &utf8)
{
    Step step;
    step.kind = Step::Keys;
    step.rejected = splitAscii(transliterate(utf8), &step.data);
    m_state = Typing;
    return step;
}

Step Logic::next()
{
    if (busy() || m_queue.empty()) return Step();
    const std::string utf8 = m_queue.front().utf8;
    const size_t texts = m_queue.front().texts;
    m_queue.pop_front();
    std::string ascii;
    // Pure ASCII is typed, so that the clipboard is left alone.
    if (mode() == protocol::TextAscii || splitAscii(utf8, &ascii) == 0) {
        Step step = keys(utf8);
        step.texts = texts;
        return step;
    }
    m_current = utf8;
    m_state = Offered;
    Step step;
    step.kind = Step::Paste;
    step.data = utf8;
    step.texts = texts;
    return step;
}

void Logic::pasteSent(uint64_t now)
{
    if (m_state != Offered) return;
    m_sentAt = now;
    m_state = Sent;
}

bool Logic::dataRequested(uint64_t now)
{
    if (m_state == Taken) return true;
    if (m_state != Sent || now - m_sentAt > kPasteWindowMs) return false;
    m_state = Taken;
    m_current.clear();
    return true;
}

bool Logic::timeout(uint64_t now, Step *step)
{
    if (m_state != Sent || now - m_sentAt <= kPasteWindowMs) return false;
    m_refused = true;
    *step = keys(m_current);
    m_current.clear();
    return true;
}

void Logic::finish()
{
    m_current.clear();
    m_state = Free;
}

void Logic::clear()
{
    m_queue.clear();
    finish();
}

} // namespace text
} // namespace flyingfish
