// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003: the control interface on the
// system bus, as described in data/it.michelebrami.sfos_flying_fish.xml. The messages are handled
// by hand, so that every refused call is seen and logged.
#pragma once

#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtCore/QVariantMap>
#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusMessage>
#include <QtDBus/QDBusServiceWatcher>
#include <QtDBus/QDBusVirtualObject>

#include "dconfsettings.h"
#include "service.h"
#include "settings.h"

namespace flyingfish {

class Control;

class Service : public QDBusVirtualObject {
    Q_OBJECT
public:
    Service(Control &control, const Settings &settings, QObject *parent = 0);

    // Takes the object and the name on the bus. False when the bus refuses.
    bool start();

    QString introspect(const QString &path) const override;
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override;

private slots:
    void onStatusChanged();
    void onPoll();
    void onIdle();
    void onNameLeft(const QString &name);

private:
    service::Status status() const;
    void scheduleExit();
    void watchOwner(const QString &caller);
    void clearOwner();
    uint64_t now() const;

    Control &m_control;
    const Settings m_settings;
    QDBusConnection m_bus;
    DconfSettings m_store;
    service::IdleExit m_idle;
    service::RunOwner m_owner;
    QDBusServiceWatcher m_watcher;
    QTimer m_idleTimer;
    QTimer m_poll;
    std::vector<std::string> m_addresses;
    std::string m_fingerprint;
};

} // namespace flyingfish
