// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-SEC-006: the layout settings and their record, through dconf. Only the three
// layout values and the program's own record are written; no right beyond those of the user is
// needed. Writes return when the value is stored, so a process may end right after them. No Qt:
// its "signals" macro collides with the headers of the settings library.
#pragma once

#include "layoutoverride.h"
#include "orientation.h"

typedef struct _DConfClient DConfClient;

namespace flyingfish {

class DconfSettings : public layout::Settings {
public:
    DconfSettings();
    ~DconfSettings();

    bool read(layout::Setting s, std::string *value) override;
    void write(layout::Setting s, const std::string &value) override;
    void unset(layout::Setting s) override;
    bool readSaved(layout::Setting s, std::string *record) override;
    void writeSaved(layout::Setting s, const std::string &record) override;
    void removeSaved(layout::Setting s) override;
    void sync() override {} // every write is synchronous

    // REQ-FUNC-003: the forced ASCII setting of the user.
    bool forceAscii();
    void setForceAscii(bool force);

private:
    DconfSettings(const DconfSettings &) = delete;
    DconfSettings &operator=(const DconfSettings &) = delete;

    bool readKey(const std::string &key, std::string *value);
    void writeKey(const std::string &key, const std::string *value);

    DConfClient *m_client;
};

// REQ-FUNC-004, REQ-SEC-006: the compositor's orientation lock and the program's records of it.
class DconfOrientation : public orientation::Settings {
public:
    DconfOrientation();
    ~DconfOrientation();

    bool read(orientation::Key k, std::string *value) override;
    void write(orientation::Key k, const std::string &value) override;
    void unset(orientation::Key k) override;

private:
    DconfOrientation(const DconfOrientation &) = delete;
    DconfOrientation &operator=(const DconfOrientation &) = delete;

    DConfClient *m_client;
};

} // namespace flyingfish
