// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002: keeps the phone's keyboard layout at "us" while text can be typed, and puts the
// user's own settings back. The settings themselves are reached through Settings; no Qt here.
#pragma once

#include <string>

namespace flyingfish {
namespace layout {

// The compositor's settings that decide what a key gives. Rules and model stay as they are.
enum Setting { Layout, Variant, Options, kSettings };

// What each setting holds while the override applies, and what the compositor uses when unset.
extern const char *const kWanted[kSettings];
extern const char *const kDefault[kSettings];

// The compositor's values and the record of what they were, which has to survive the process.
class Settings {
public:
    virtual ~Settings() {}
    // False when the value is not set.
    virtual bool read(Setting s, std::string *value) = 0;
    virtual void write(Setting s, const std::string &value) = 0;
    virtual void unset(Setting s) = 0;
    virtual bool readSaved(Setting s, std::string *record) = 0;
    virtual void writeSaved(Setting s, const std::string &record) = 0;
    virtual void removeSaved(Setting s) = 0;
    // Returns when the writes made so far are stored.
    virtual void sync() = 0;
};

enum class Applied {
    Unchanged, // the wanted values were already in effect
    Changed,   // written now: the compositor needs a moment
    Failed     // a value could not be written
};

// Records each value before it is replaced, so that restore() works after a crash as well. A value
// changed by someone else since the last call is recorded anew and replaced again.
Applied apply(Settings &settings);

// Puts the recorded values back and removes the record. A setting that no longer holds the wanted
// value was changed by someone else and is left alone. Safe without a record.
void restore(Settings &settings);

} // namespace layout
} // namespace flyingfish
