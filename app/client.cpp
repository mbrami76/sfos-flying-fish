// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003
#include "client.h"

#include <QtDBus/QDBusArgument>
#include <QtDBus/QDBusError>
#include <QtDBus/QDBusPendingCall>
#include <QtDBus/QDBusPendingCallWatcher>
#include <QtDBus/QDBusPendingReply>
#include <QtDBus/QDBusServiceWatcher>

namespace flyingfish {

namespace {

const char kName[] = "it.michelebrami.sfos_flying_fish";
const char kPath[] = "/it/michelebrami/sfos_flying_fish";
// The first call also starts the service.
const int kCallMilliseconds = 10000;
const int kStopMilliseconds = 2000;

int problemOf(const QDBusError &error)
{
    if (error.name() == QLatin1String("it.michelebrami.sfos_flying_fish.Error.StartFailed"))
        return Client::StartFailed;
    switch (error.type()) {
    case QDBusError::ServiceUnknown:
    case QDBusError::Disconnected:
    case QDBusError::UnknownObject:
        return Client::Unavailable;
    case QDBusError::AccessDenied:
        return Client::Denied;
    case QDBusError::NoReply:
    case QDBusError::Timeout:
    case QDBusError::TimedOut:
        return Client::TimedOut;
    default:
        return error.name().startsWith(QLatin1String("org.freedesktop.DBus.Error.Spawn"))
                   || error.name().startsWith(QLatin1String("org.freedesktop.systemd1."))
            ? Client::Unavailable : Client::Failed;
    }
}

// A value of the status, or an empty one when it is missing or of another type.
QVariant value(const QVariantMap &map, const char *key, QVariant::Type type)
{
    const QVariant v = map.value(QLatin1String(key));
    return v.type() == type ? v : QVariant();
}

std::string text(const QVariantMap &map, const char *key)
{
    const QString s = value(map, key, QVariant::String).toString();
    // Every value taken here is short; a longer one is not one.
    return s.size() > 128 ? std::string("?") : std::string(s.toLatin1().constData(), size_t(s.size()));
}

} // namespace

Client::Client(const QDBusConnection &bus, QObject *parent)
    : QObject(parent), m_bus(bus),
      m_known(false), m_running(false), m_connected(false), m_forceAscii(false),
      m_shown(false), m_reading(false), m_again(false), m_starting(false), m_ended(false), m_owns(false),
      m_stopText(appview::StopSilent), m_readProblem(NoProblem), m_actionProblem(NoProblem)
{
    m_bus.connect(kName, kPath, kName, "StatusChanged", this, SLOT(refresh()));
    QDBusServiceWatcher *owner = new QDBusServiceWatcher(kName, m_bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(owner, SIGNAL(serviceOwnerChanged(QString,QString,QString)),
            this, SLOT(onOwner(QString,QString,QString)));
}

QDBusMessage Client::method(const char *member)
{
    return QDBusMessage::createMethodCall(kName, kPath, kName, member);
}

void Client::send(const QDBusMessage &message, const char *slot)
{
    QDBusPendingCallWatcher *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(message, kCallMilliseconds), this);
    connect(watcher, SIGNAL(finished(QDBusPendingCallWatcher*)), this, slot);
}

void Client::refresh()
{
    if (m_ended) return;
    if (m_reading) {
        m_again = true;
        return;
    }
    m_reading = true;
    send(method("GetStatus"), SLOT(onStatus(QDBusPendingCallWatcher*)));
}

void Client::onStatus(QDBusPendingCallWatcher *watcher)
{
    watcher->deleteLater();
    m_reading = false;
    if (watcher->isError()) {
        m_readProblem = problemOf(watcher->error());
        wipe();
        emit changed();
    } else {
        apply(watcher->reply());
    }
    if (m_again) {
        m_again = false;
        refresh();
    }
}

void Client::apply(const QDBusMessage &reply)
{
    if (reply.signature() != QLatin1String("a{sv}")) {
        m_readProblem = Failed;
        wipe();
        emit changed();
        return;
    }
    QVariantMap map = qdbus_cast<QVariantMap>(reply.arguments().at(0).value<QDBusArgument>());
    QVariant taken = map.take(QLatin1String("password"));
    QString password = taken.type() == QVariant::String ? taken.toString() : QString();
    taken.clear();

    m_known = true;
    m_readProblem = NoProblem;
    m_running = value(map, "running", QVariant::Bool).toBool();
    if (!m_running) m_owns = false;
    m_connected = m_running && value(map, "connected", QVariant::Bool).toBool();
    m_forceAscii = value(map, "forceAscii", QVariant::Bool).toBool();
    m_peer = m_connected ? QString::fromStdString(appview::addressText(text(map, "peer"))) : QString();
    m_stopText = m_running ? appview::StopSilent : appview::stopText(text(map, "stopReason"));

    std::vector<std::string> addresses;
    const QStringList listed = value(map, "addresses", QVariant::StringList).toStringList();
    for (int i = 0; i < listed.size() && i < 64; ++i)
        if (listed.at(i).size() <= 45) addresses.push_back(listed.at(i).toStdString());
    m_urls.clear();
    if (m_running) {
        const std::vector<std::string> urls = appview::urls(addresses);
        for (size_t i = 0; i < urls.size(); ++i) m_urls << QString::fromStdString(urls[i]);
    }
    const std::string fingerprint = m_running ? text(map, "fingerprint") : std::string();
    m_shortFingerprint = QString::fromStdString(appview::shortFingerprint(fingerprint));
    m_fullFingerprint = QString::fromStdString(appview::groupedFingerprint(fingerprint));

    // Kept only while the screen shows it.
    if (m_shown && m_running) {
        m_secret.set(password.utf16(), size_t(password.size()));
        emit secretChanged();
    } else {
        wipe();
    }
    // In place: the copy taken from the reply is the only one this class made.
    if (password.isDetached()) password.fill(QLatin1Char('\0'));

    emit changed();
    notice();
}

void Client::notice()
{
    switch (m_notices.update(m_running, m_connected, m_peer.toStdString())) {
    case appview::Notices::Connected: emit pcConnected(m_peer); break;
    case appview::Notices::Disconnected: emit pcDisconnected(); break;
    case appview::Notices::Close: emit noticeClosed(); break;
    case appview::Notices::None: break;
    }
}

void Client::wipe()
{
    m_secret.clear();
    emit secretChanged();
}

// The service is gone and its server with it. No call here: a call would start it again.
void Client::forget()
{
    m_running = m_connected = m_owns = false;
    m_peer.clear();
    m_urls.clear();
    m_shortFingerprint.clear();
    m_fullFingerprint.clear();
    wipe();
    emit changed();
    notice();
}

void Client::onOwner(const QString &, const QString &oldOwner, const QString &newOwner)
{
    if (!oldOwner.isEmpty()) forget();
    if (!newOwner.isEmpty()) refresh();
}

void Client::setShown(bool shown)
{
    if (shown == m_shown) return;
    m_shown = shown;
    emit shownChanged();
    if (shown) refresh();
    else wipe();
}

void Client::start()
{
    if (m_ended || m_starting || m_running) return;
    m_starting = true;
    m_actionProblem = NoProblem;
    emit changed();
    send(method("Start"), SLOT(onStarted(QDBusPendingCallWatcher*)));
}

void Client::onStarted(QDBusPendingCallWatcher *watcher)
{
    m_starting = false;
    const QVariant owner = watcher->isError() ? QVariant() : watcher->reply().arguments().value(0);
    m_owns = owner.type() == QVariant::Bool && owner.toBool();
    onDone(watcher);
}

void Client::stop()
{
    m_actionProblem = NoProblem;
    send(method("Stop"), SLOT(onDone(QDBusPendingCallWatcher*)));
}

void Client::setForceAscii(bool force)
{
    m_actionProblem = NoProblem;
    QDBusMessage message = method("SetForceAscii");
    message << force;
    send(message, SLOT(onDone(QDBusPendingCallWatcher*)));
}

void Client::onDone(QDBusPendingCallWatcher *watcher)
{
    watcher->deleteLater();
    if (watcher->isError()) m_actionProblem = problemOf(watcher->error());
    emit changed();
    refresh();
}

// Reads the status only.
void Client::retry()
{
    m_actionProblem = m_readProblem = NoProblem;
    emit changed();
    refresh();
}

void Client::shutdown()
{
    if (m_ended) return;
    m_ended = true;
    // A Start still on its way needs nothing: its run ends when this application leaves the bus.
    if (m_owns) {
        QDBusMessage message = method("Stop");
        // A service that is not there has no server to stop.
        message.setAutoStartService(false);
        m_bus.call(message, QDBus::Block, kStopMilliseconds);
    }
    wipe();
    emit noticeClosed();
}

} // namespace flyingfish
