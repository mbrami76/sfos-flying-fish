// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003: the only way from the
// application to the privileged part.
#pragma once

#include <QtCore/QObject>
#include <QtCore/QStringList>
#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusMessage>

#include "appview.h"

class QDBusPendingCallWatcher;

namespace flyingfish {

class Client : public QObject
{
    Q_OBJECT
    Q_ENUMS(Problem)
    // False until a status was read.
    Q_PROPERTY(bool known READ known NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(QString peer READ peer NOTIFY changed)
    Q_PROPERTY(QStringList urls READ urls NOTIFY changed)
    Q_PROPERTY(QString shortFingerprint READ shortFingerprint NOTIFY changed)
    Q_PROPERTY(QString fullFingerprint READ fullFingerprint NOTIFY changed)
    Q_PROPERTY(bool forceAscii READ forceAscii NOTIFY changed)
    Q_PROPERTY(int stopText READ stopText NOTIFY changed)
    Q_PROPERTY(int problem READ problem NOTIFY changed)
    Q_PROPERTY(bool starting READ starting NOTIFY changed)
    // Whether the screen that shows the password is in front of the user.
    Q_PROPERTY(bool shown READ shown WRITE setShown NOTIFY shownChanged)

public:
    enum Problem { NoProblem, Unavailable, Denied, TimedOut, StartFailed, Failed };

    explicit Client(const QDBusConnection &bus, QObject *parent = 0);

    bool known() const { return m_known; }
    bool running() const { return m_running; }
    bool connected() const { return m_connected; }
    QString peer() const { return m_peer; }
    QStringList urls() const { return m_urls; }
    QString shortFingerprint() const { return m_shortFingerprint; }
    QString fullFingerprint() const { return m_fullFingerprint; }
    bool forceAscii() const { return m_forceAscii; }
    int stopText() const { return m_stopText; }
    int problem() const { return m_actionProblem != NoProblem ? m_actionProblem : m_readProblem; }
    bool starting() const { return m_starting; }
    bool shown() const { return m_shown; }
    void setShown(bool shown);
    // Never a property: the password is painted from here.
    const appview::Secret &secret() const { return m_secret; }

    // Start is sent for this call and for nothing else; only a press of the button may make it.
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void setForceAscii(bool force);
    // Stops a server this application owns before it ends; returns when the reply came or after
    // 2 s. A run of another caller is left alone.
    void shutdown();

public slots:
    void refresh();

signals:
    void changed();
    void shownChanged();
    void secretChanged();
    void pcConnected(const QString &peer);
    void pcDisconnected();
    void noticeClosed();

private slots:
    void onStatus(QDBusPendingCallWatcher *watcher);
    void onStarted(QDBusPendingCallWatcher *watcher);
    void onDone(QDBusPendingCallWatcher *watcher);
    void onOwner(const QString &name, const QString &oldOwner, const QString &newOwner);

private:
    static QDBusMessage method(const char *member);
    void send(const QDBusMessage &message, const char *slot);
    void apply(const QDBusMessage &reply);
    void notice();
    void forget();
    void wipe();

    QDBusConnection m_bus;
    appview::Secret m_secret;
    appview::Notices m_notices;
    bool m_known, m_running, m_connected, m_forceAscii;
    bool m_shown, m_reading, m_again, m_starting, m_ended;
    // The running server was started by this application.
    bool m_owns;
    int m_stopText, m_readProblem, m_actionProblem;
    QString m_peer, m_shortFingerprint, m_fullFingerprint;
    QStringList m_urls;
};

} // namespace flyingfish
