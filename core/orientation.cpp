// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-004
#include "orientation.h"

namespace flyingfish {
namespace orientation {

namespace {

// The record of the previous value is "-" for a setting that was not set, or "=" and the value.
const char kUnset = '-';
const char kValue = '=';

// Whether the setting still holds what was written over the user's own.
bool stillOurs(Settings &settings)
{
    std::string written, now;
    return settings.read(Written, &written) && settings.read(Value, &now) && now == written;
}

void forget(Settings &settings)
{
    settings.unset(Previous);
    settings.unset(Written);
}

} // namespace

bool apply(Settings &settings, const char *wanted)
{
    std::string previous, stored;
    if (!settings.read(Previous, &previous) || !stillOurs(settings)) {
        std::string value;
        previous = settings.read(Value, &value) ? kValue + value : std::string(1, kUnset);
        settings.write(Previous, previous);
    }
    // Both records before the value: without them it could not be put back.
    settings.write(Written, wanted);
    if (!settings.read(Previous, &stored) || stored != previous
        || !settings.read(Written, &stored) || stored != wanted) {
        forget(settings);
        return false;
    }
    settings.write(Value, wanted);
    return true;
}

void restore(Settings &settings)
{
    std::string previous;
    if (settings.read(Previous, &previous) && !previous.empty() && stillOurs(settings)) {
        if (previous[0] == kValue) settings.write(Value, previous.substr(1));
        else if (previous[0] == kUnset) settings.unset(Value);
    }
    forget(settings);
}

} // namespace orientation
} // namespace flyingfish
