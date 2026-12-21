// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-004: holds the phone's screen in portrait or landscape and puts the user's own setting
// back. The setting itself is reached through Settings; no Qt here.
#pragma once

#include <string>

namespace flyingfish {
namespace orientation {

// The compositor's orientation setting and the two records of an override, which have to survive
// the process: what the setting was, and what was written over it.
enum Key { Value, Previous, Written };

class Settings {
public:
    virtual ~Settings() {}
    // False when the key is not set.
    virtual bool read(Key k, std::string *value) = 0;
    virtual void write(Key k, const std::string &value) = 0;
    virtual void unset(Key k) = 0;
};

// Writes "portrait" or "landscape". False when the records could not be made: nothing is changed.
bool apply(Settings &settings, const char *wanted);

// Puts the recorded value back and removes the records. A setting that no longer holds what was
// written was changed by someone else and is left alone. Safe without a record.
void restore(Settings &settings);

} // namespace orientation
} // namespace flyingfish
