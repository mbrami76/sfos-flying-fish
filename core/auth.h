// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-005: the password of one server run and the delay after wrong ones. No
// Qt, no clock and no random source of its own: both are given by the caller.
#pragma once

#include <cstddef>
#include <cstdint>

namespace flyingfish {
namespace auth {

// Letters without i, l, o and digits without 0, 1: 31 symbols that are not mistaken for others.
const char kAlphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
const unsigned kSymbols = sizeof kAlphabet - 1;
const size_t kPasswordChars = 9;
const size_t kGroupChars = 3;
// xxx-xxx-xxx: a hyphen between the groups.
const size_t kShownChars = kPasswordChars + kPasswordChars / kGroupChars - 1;

// Fills out with random bytes; false when it cannot.
typedef bool (*Random)(void *context, uint8_t *out, size_t size);

// Overwrites memory in a way the compiler does not remove.
void wipe(void *data, size_t size);

class Password {
public:
    Password();
    ~Password();

    // A new one. False when the random source fails; no password is set then.
    bool generate(Random random, void *context);
    void clear();
    bool isSet() const { return m_set; }

    // xxx-xxx-xxx and a terminating NUL; empty when no password is set.
    void shown(char out[kShownChars + 1]) const;

    // What the user typed: the nine symbols, in either case, each hyphen between the groups
    // typed or not. The time taken does not depend on the password.
    bool matches(const uint8_t *entry, size_t size) const;

private:
    Password(const Password &);
    Password &operator=(const Password &);

    char m_chars[kPasswordChars];
    bool m_set;
};

const unsigned kFreeFailures = 3;  // wrong attempts that cost nothing
const unsigned kMaxWaitSeconds = 60;
const unsigned kMaxFailures = 30;  // in a row: the server stops

// One for the whole server, not one per connection.
class RateLimiter {
public:
    RateLimiter() : m_failures(0), m_until(0) {}

    void reset();
    // Seconds before the next attempt is looked at; 0 when it is looked at now.
    unsigned waitSeconds(uint64_t now) const;
    // A wrong password that was looked at. True when the server has to stop.
    bool failed(uint64_t now);

private:
    unsigned m_failures;
    uint64_t m_until;
};

} // namespace auth
} // namespace flyingfish
