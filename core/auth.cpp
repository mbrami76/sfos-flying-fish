// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-005
#include "auth.h"

#include <cstring>

namespace flyingfish {
namespace auth {

void wipe(void *data, size_t size)
{
    volatile uint8_t *p = static_cast<volatile uint8_t *>(data);
    while (size--) *p++ = 0;
}

Password::Password() : m_set(false) { wipe(m_chars, sizeof m_chars); }

Password::~Password() { clear(); }

void Password::clear()
{
    wipe(m_chars, sizeof m_chars);
    m_set = false;
}

bool Password::generate(Random random, void *context)
{
    clear();
    // Bytes above the largest multiple of the alphabet size are thrown away, so that every
    // symbol is equally likely.
    const unsigned limit = 256 - 256 % kSymbols;
    uint8_t bytes[16];
    size_t filled = 0;
    // A sound source needs one or two rounds; a broken one must not keep the program here.
    for (int round = 0; round < 64 && filled < kPasswordChars; ++round) {
        if (!random(context, bytes, sizeof bytes)) break;
        for (size_t i = 0; i < sizeof bytes && filled < kPasswordChars; ++i)
            if (bytes[i] < limit) m_chars[filled++] = kAlphabet[bytes[i] % kSymbols];
    }
    wipe(bytes, sizeof bytes);
    if (filled != kPasswordChars) {
        clear();
        return false;
    }
    m_set = true;
    return true;
}

void Password::shown(char out[kShownChars + 1]) const
{
    std::memset(out, 0, kShownChars + 1);
    if (!m_set) return;
    for (size_t i = 0, at = 0; i < kPasswordChars; ++i) {
        if (i && i % kGroupChars == 0) out[at++] = '-';
        out[at++] = m_chars[i];
    }
}

bool Password::matches(const uint8_t *entry, size_t size) const
{
    if (!entry) size = 0;
    // Every branch depends on the entry only; all differences are gathered, none ends the loop.
    volatile unsigned difference = m_set ? 0u : 1u;
    size_t at = 0;
    for (size_t i = 0; i < kPasswordChars; ++i) {
        if (i && i % kGroupChars == 0 && at < size && entry[at] == '-') ++at;
        unsigned c = at < size ? entry[at] : 0;
        ++at;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        difference = difference | (c ^ unsigned(uint8_t(m_chars[i])));
    }
    difference = difference | (at == size ? 0u : 1u);
    return difference == 0;
}

void RateLimiter::reset()
{
    m_failures = 0;
    m_until = 0;
}

unsigned RateLimiter::waitSeconds(uint64_t now) const
{
    return now < m_until ? unsigned((m_until - now + 999) / 1000) : 0;
}

bool RateLimiter::failed(uint64_t now)
{
    ++m_failures;
    if (m_failures > kFreeFailures) {
        const unsigned step = m_failures - kFreeFailures - 1; // 1, 2, 4 ... seconds
        const unsigned seconds = step < 6 ? 1u << step : kMaxWaitSeconds;
        m_until = now + uint64_t(seconds) * 1000;
    }
    return m_failures >= kMaxFailures;
}

} // namespace auth
} // namespace flyingfish
