// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-003: a caller of Start that stays on the bus, as the application does, so that the run
// has an owner. Prints what the reply said and ends only when killed.
#include <QtCore/QCoreApplication>
#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusMessage>

#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    const char name[] = "it.michelebrami.sfos_flying_fish";
    const QDBusMessage reply = QDBusConnection::systemBus().call(
        QDBusMessage::createMethodCall(name, "/it/michelebrami/sfos_flying_fish", name, "Start"));
    if (reply.type() == QDBusMessage::ReplyMessage)
        std::printf("owner=%d\n", int(reply.arguments().value(0).toBool()));
    else
        std::printf("error %s\n", qPrintable(reply.errorName()));
    std::fflush(stdout);
    return application.exec();
}
