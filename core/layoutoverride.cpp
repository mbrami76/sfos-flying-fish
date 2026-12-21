// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002
#include "layoutoverride.h"

namespace flyingfish {
namespace layout {

const char *const kWanted[kSettings] = { "us", "", "" };
const char *const kDefault[kSettings] = { "us", "", "" };

namespace {

// A record is "-" for a value that was not set, or "=" followed by the value.
const char kUnset = '-';
const char kValue = '=';

std::string effective(Settings &settings, Setting s)
{
    std::string value;
    return settings.read(s, &value) ? value : std::string(kDefault[s]);
}

// Whether someone else chose another layout since the record was made. The recorded values belong
// to the old one then. The recorded layout itself is not a change: a run may have ended between
// two writes.
bool replaced(Settings &settings)
{
    std::string record;
    if (!settings.readSaved(Layout, &record)) return false;
    const std::string now = effective(settings, Layout);
    const std::string old = !record.empty() && record[0] == kValue ? record.substr(1) : kDefault[Layout];
    return now != kWanted[Layout] && now != old;
}

void forget(Settings &settings)
{
    for (int i = 0; i < kSettings; ++i) settings.removeSaved(Setting(i));
    settings.sync();
}

} // namespace

Applied apply(Settings &settings)
{
    if (replaced(settings)) forget(settings);
    bool differs[kSettings];
    bool any = false;
    for (int i = 0; i < kSettings; ++i) {
        differs[i] = effective(settings, Setting(i)) != kWanted[i];
        any = any || differs[i];
    }
    if (!any) return Applied::Unchanged;

    // All records before the first write. The layout is always among them: it tells later whether
    // the others still fit. Without a record a value could not be put back, so nothing is written.
    for (int i = 0; i < kSettings; ++i) {
        const Setting s = Setting(i);
        std::string stored;
        if (!differs[i] && !(s == Layout && !settings.readSaved(s, &stored))) continue;
        std::string value;
        const std::string record = settings.read(s, &value) ? kValue + value : std::string(1, kUnset);
        settings.writeSaved(s, record);
        settings.sync();
        if (!settings.readSaved(s, &stored) || stored != record) return Applied::Failed;
    }
    // The layout last: a variant of the old layout may not exist for "us", and the compositor takes
    // no further change after a keymap it cannot build.
    for (int i = kSettings - 1; i >= 0; --i) {
        if (!differs[i]) continue;
        const Setting s = Setting(i);
        settings.write(s, kWanted[i]);
        settings.sync();
        if (effective(settings, s) != kWanted[i]) return Applied::Failed;
    }
    return Applied::Changed;
}

// The layout first, for the same reason.
void restore(Settings &settings)
{
    if (replaced(settings)) forget(settings);
    for (int i = 0; i < kSettings; ++i) {
        const Setting s = Setting(i);
        std::string record;
        if (!settings.readSaved(s, &record)) continue;
        if (effective(settings, s) == kWanted[i] && !record.empty()) {
            if (record[0] == kValue) settings.write(s, record.substr(1));
            else if (record[0] == kUnset) settings.unset(s);
            settings.sync();
        }
        settings.removeSaved(s);
        settings.sync();
    }
}

} // namespace layout
} // namespace flyingfish
