// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002
#include "dconfsettings.h"

#include <dconf/dconf.h>

namespace flyingfish {

namespace {

const char kForceAsciiKey[] = "/apps/sfos-flying-fish/force-ascii";
const char *const kName[layout::kSettings] = { "layout", "variant", "options" };

std::string valueKey(layout::Setting s) { return std::string("/desktop/lipstick-jolla-home/") + kName[s]; }
std::string savedKey(layout::Setting s) { return std::string("/apps/sfos-flying-fish/saved-layout/") + kName[s]; }

const char *const kOrientationKey[] = { "/lipstick/orientationLock",
                                        "/apps/sfos-flying-fish/saved-orientation/previous",
                                        "/apps/sfos-flying-fish/saved-orientation/written" };

} // namespace

DconfSettings::DconfSettings() : m_client(dconf_client_new()) {}

DconfSettings::~DconfSettings() { g_object_unref(m_client); }

// A value of another type is not the compositor's setting and counts as not set.
bool DconfSettings::readKey(const std::string &key, std::string *value)
{
    GVariant *v = dconf_client_read(m_client, key.c_str());
    if (!v) return false;
    const bool text = g_variant_is_of_type(v, G_VARIANT_TYPE_STRING);
    if (text) *value = g_variant_get_string(v, 0);
    g_variant_unref(v);
    return text;
}

// A null value resets the key. A failure shows in the next read.
void DconfSettings::writeKey(const std::string &key, const std::string *value)
{
    GError *error = 0;
    GVariant *v = value ? g_variant_new_string(value->c_str()) : 0;
    if (!dconf_client_write_sync(m_client, key.c_str(), v, 0, 0, &error)) g_clear_error(&error);
}

bool DconfSettings::read(layout::Setting s, std::string *value) { return readKey(valueKey(s), value); }
void DconfSettings::write(layout::Setting s, const std::string &value) { writeKey(valueKey(s), &value); }
void DconfSettings::unset(layout::Setting s) { writeKey(valueKey(s), 0); }
bool DconfSettings::readSaved(layout::Setting s, std::string *record) { return readKey(savedKey(s), record); }
void DconfSettings::writeSaved(layout::Setting s, const std::string &record) { writeKey(savedKey(s), &record); }
void DconfSettings::removeSaved(layout::Setting s) { writeKey(savedKey(s), 0); }

bool DconfSettings::forceAscii()
{
    GVariant *v = dconf_client_read(m_client, kForceAsciiKey);
    if (!v) return false;
    const bool force = g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN) && g_variant_get_boolean(v);
    g_variant_unref(v);
    return force;
}

void DconfSettings::setForceAscii(bool force)
{
    GError *error = 0;
    if (!dconf_client_write_sync(m_client, kForceAsciiKey, g_variant_new_boolean(force), 0, 0, &error))
        g_clear_error(&error);
}

DconfOrientation::DconfOrientation() : m_client(dconf_client_new()) {}

DconfOrientation::~DconfOrientation() { g_object_unref(m_client); }

bool DconfOrientation::read(orientation::Key k, std::string *value)
{
    GVariant *v = dconf_client_read(m_client, kOrientationKey[k]);
    if (!v) return false;
    const bool text = g_variant_is_of_type(v, G_VARIANT_TYPE_STRING);
    if (text) *value = g_variant_get_string(v, 0);
    g_variant_unref(v);
    return text;
}

void DconfOrientation::write(orientation::Key k, const std::string &value)
{
    GError *error = 0;
    if (!dconf_client_write_sync(m_client, kOrientationKey[k], g_variant_new_string(value.c_str()), 0, 0, &error))
        g_clear_error(&error);
}

void DconfOrientation::unset(orientation::Key k)
{
    GError *error = 0;
    if (!dconf_client_write_sync(m_client, kOrientationKey[k], 0, 0, 0, &error)) g_clear_error(&error);
}

} // namespace flyingfish
