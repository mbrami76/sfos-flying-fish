// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003
#include "busservice.h"

#include <QtCore/QCoreApplication>
#include <QtDBus/QDBusConnectionInterface>
#include <QtDBus/QDBusReply>

#include <arpa/inet.h>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>

#include "control.h"
#include "eventlog.h"
#include "version.h"

namespace flyingfish {

namespace {

const char kName[] = "it.michelebrami.sfos_flying_fish";
const char kPath[] = "/it/michelebrami/sfos_flying_fish";
const char kStartFailed[] = "it.michelebrami.sfos_flying_fish.Error.StartFailed";
// Addresses and fingerprint change without telling anyone.
const int kPollMilliseconds = 1000;

enum Method { Start = 1, Stop = 2, ForceAscii = 3 };
enum Refusal { Caller = 1, Arguments = 2, UnknownMethod = 3 };

void logEvent(protocol::LogEvent event, uint32_t first)
{
    char line[96];
    protocol::formatLogLine(event, 0, first, 0, line, sizeof line);
    std::fprintf(stderr, "%s\n", line);
}

// Reads the list of the kernel; no socket is bound or connected.
std::vector<std::string> readAddresses(const std::vector<std::string> &interfaces)
{
    std::vector<service::InterfaceAddress> found;
    ifaddrs *list = 0;
    if (getifaddrs(&list) != 0) return std::vector<std::string>();
    for (ifaddrs *i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr) continue;
        const int family = i->ifa_addr->sa_family;
        if (family != AF_INET && family != AF_INET6) continue;
        const void *bytes = family == AF_INET
            ? static_cast<const void *>(&reinterpret_cast<const sockaddr_in *>(i->ifa_addr)->sin_addr)
            : static_cast<const void *>(&reinterpret_cast<const sockaddr_in6 *>(i->ifa_addr)->sin6_addr);
        found.push_back({net::NetAddress::fromBytes(family == AF_INET6, bytes), i->ifa_name,
                         (i->ifa_flags & IFF_UP) != 0});
    }
    freeifaddrs(list);
    return service::statusAddresses(found, interfaces);
}

std::string readFile(const std::string &path)
{
    std::ifstream file(path.c_str());
    char buffer[128];
    file.read(buffer, sizeof buffer);
    return std::string(buffer, size_t(file.gcount()));
}

} // namespace

Service::Service(Control &control, const Settings &settings, QObject *parent)
    : QDBusVirtualObject(parent), m_control(control), m_settings(settings),
      m_bus(QDBusConnection::systemBus()), m_idle(0)
{
    m_idle = service::IdleExit(now());
    m_watcher.setConnection(m_bus);
    m_watcher.setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
    connect(&m_watcher, SIGNAL(serviceUnregistered(QString)), this, SLOT(onNameLeft(QString)));
    m_control.setForceAscii(m_store.forceAscii());
    m_idleTimer.setSingleShot(true);
    connect(&m_idleTimer, SIGNAL(timeout()), this, SLOT(onIdle()));
    connect(&m_poll, SIGNAL(timeout()), this, SLOT(onPoll()));
    connect(&m_control, SIGNAL(statusChanged()), this, SLOT(onStatusChanged()));
}

bool Service::start()
{
    m_addresses = readAddresses(m_settings.interfaces);
    m_fingerprint = readFile(m_settings.publicDir + "/fingerprint");
    if (!m_bus.registerVirtualObject(kPath, this) || !m_bus.registerService(kName)) return false;
    m_poll.start(kPollMilliseconds);
    scheduleExit();
    return true;
}

uint64_t Service::now() const
{
    timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return uint64_t(t.tv_sec) * 1000 + uint64_t(t.tv_nsec) / 1000000;
}

void Service::scheduleExit()
{
    const uint64_t at = m_idle.deadline();
    if (!at) {
        m_idleTimer.stop();
        return;
    }
    const uint64_t t = now();
    m_idleTimer.start(at > t ? int(at - t) + 1 : 0);
}

void Service::onIdle()
{
    if (!m_idle.due(now())) {
        scheduleExit();
        return;
    }
    // Without the name a new call starts a new process.
    m_bus.unregisterService(kName);
    QCoreApplication::quit();
}

void Service::watchOwner(const QString &caller)
{
    m_watcher.setWatchedServices(QStringList(caller));
    // The caller may have left before the watch was in place. Asked after it, so that a name gone
    // at any time is seen here or reported by the watcher.
    const QDBusReply<bool> present = m_bus.interface()->isServiceRegistered(caller);
    if (!present.isValid() || !present.value()) onNameLeft(caller);
}

void Service::clearOwner()
{
    m_owner.stopped();
    m_watcher.setWatchedServices(QStringList());
}

void Service::onNameLeft(const QString &name)
{
    if (m_owner.left(name.toStdString())) m_control.stop(control::StopOwnerGone);
}

void Service::onStatusChanged()
{
    if (!m_control.running()) clearOwner();
    m_idle.setRunning(m_control.running(), now());
    scheduleExit();
    m_bus.send(QDBusMessage::createSignal(kPath, kName, "StatusChanged"));
}

void Service::onPoll()
{
    const std::vector<std::string> addresses = readAddresses(m_settings.interfaces);
    const std::string fingerprint = readFile(m_settings.publicDir + "/fingerprint");
    if (addresses == m_addresses && fingerprint == m_fingerprint) return;
    m_addresses = addresses;
    m_fingerprint = fingerprint;
    m_bus.send(QDBusMessage::createSignal(kPath, kName, "StatusChanged"));
}

service::Status Service::status() const
{
    service::ServerState state;
    state.running = m_control.running();
    char password[auth::kShownChars + 1];
    if (m_control.password(password)) state.password = password;
    auth::wipe(password, sizeof password);
    state.connected = m_control.connected();
    state.peer = m_control.peer().toStdString();
    state.asciiMode = m_control.textMode() == protocol::TextAscii;
    state.forceAscii = m_control.forceAscii();
    state.stopReason = m_control.stopReason();
    return service::makeStatus(state, readAddresses(m_settings.interfaces),
                               readFile(m_settings.publicDir + "/fingerprint"), version());
}

bool Service::handleMessage(const QDBusMessage &message, const QDBusConnection &connection)
{
    if (!message.interface().isEmpty() && message.interface() != kName) return false;
    const QDBusReply<uint> caller = connection.interface()->serviceUid(message.service());
    if (!service::callerAllowed(caller.isValid() ? static_cast<long long>(caller.value()) : -1, getuid())) {
        logEvent(protocol::LogEvent::CallRefused, Caller);
        connection.send(message.createErrorReply(QDBusError::AccessDenied, "not allowed"));
        return true;
    }
    m_idle.called(now());
    scheduleExit();

    const QString member = message.member();
    const bool known = member == "Start" || member == "Stop" || member == "GetStatus" || member == "SetForceAscii";
    if (!known) {
        logEvent(protocol::LogEvent::CallRefused, UnknownMethod);
        connection.send(message.createErrorReply(QDBusError::UnknownMethod, "unknown method"));
        return true;
    }
    if (message.signature() != (member == "SetForceAscii" ? "b" : "")) {
        logEvent(protocol::LogEvent::CallRefused, Arguments);
        connection.send(message.createErrorReply(QDBusError::InvalidArgs, "wrong arguments"));
        return true;
    }

    if (member == "Start") {
        logEvent(protocol::LogEvent::ControlCall, Start);
        const bool wasRunning = m_control.running();
        if (!m_control.start()) {
            connection.send(message.createErrorReply(kStartFailed, "the server could not start"));
            return true;
        }
        const std::string sender = message.service().toStdString();
        m_owner.started(sender, wasRunning);
        const bool owner = m_owner.is(sender);
        if (!wasRunning) watchOwner(message.service());
        connection.send(message.createReply(QVariant(owner)));
        return true;
    } else if (member == "Stop") {
        logEvent(protocol::LogEvent::ControlCall, Stop);
        clearOwner();
        m_control.stop();
    } else if (member == "SetForceAscii") {
        logEvent(protocol::LogEvent::ControlCall, ForceAscii);
        const bool force = message.arguments().at(0).toBool();
        m_store.setForceAscii(force);
        m_control.setForceAscii(force);
    } else {
        const service::Status s = status();
        QStringList addresses;
        for (size_t i = 0; i < s.addresses.size(); ++i) addresses << QString::fromStdString(s.addresses[i]);
        QVariantMap map;
        map["running"] = s.running;
        map["password"] = QString::fromStdString(s.password);
        map["addresses"] = addresses;
        map["fingerprint"] = QString::fromStdString(s.fingerprint);
        map["connected"] = s.connected;
        map["peer"] = QString::fromStdString(s.peer);
        map["textMode"] = QString::fromStdString(s.textMode);
        map["forceAscii"] = s.forceAscii;
        map["stopReason"] = QString::fromStdString(s.stopReason);
        map["version"] = QString::fromStdString(s.version);
        connection.send(message.createReply(QVariant(map)));
        return true;
    }
    connection.send(message.createReply());
    return true;
}

QString Service::introspect(const QString &) const
{
    return QStringLiteral(
        "  <interface name=\"it.michelebrami.sfos_flying_fish\">\n"
        "    <method name=\"Start\">\n"
        "      <arg name=\"owner\" type=\"b\" direction=\"out\"/>\n"
        "    </method>\n"
        "    <method name=\"Stop\"/>\n"
        "    <method name=\"GetStatus\">\n"
        "      <arg name=\"status\" type=\"a{sv}\" direction=\"out\"/>\n"
        "    </method>\n"
        "    <method name=\"SetForceAscii\">\n"
        "      <arg name=\"force\" type=\"b\" direction=\"in\"/>\n"
        "    </method>\n"
        "    <signal name=\"StatusChanged\"/>\n"
        "  </interface>\n");
}

} // namespace flyingfish
