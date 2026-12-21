// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-006
#include <sailfishapp.h>

#include <QtCore/QScopedPointer>
#include <QtDBus/QDBusConnection>
#include <QtGui/QGuiApplication>
#include <QtQml/QQmlContext>
#include <QtQml/qqml.h>
#include <QtQuick/QQuickView>

#include "client.h"
#include "passworditem.h"
#include "quitsignals.h"

int main(int argc, char **argv)
{
    using namespace flyingfish;
    QScopedPointer<QGuiApplication> application(SailfishApp::application(argc, argv));
    quitOnSignals(application.data());

    Client client(QDBusConnection::systemBus());
    qmlRegisterUncreatableType<Client>("FlyingFish", 1, 0, "Client", QStringLiteral("one instance, from main"));
    qmlRegisterType<PasswordItem>("FlyingFish", 1, 0, "PasswordText");

    QScopedPointer<QQuickView> view(SailfishApp::createView());
    view->rootContext()->setContextProperty(QStringLiteral("client"), &client);
    view->setSource(SailfishApp::pathTo(QStringLiteral("qml/sfos-flying-fish.qml")));
    // The server does not stay open with no screen showing it.
    QObject::connect(application.data(), &QCoreApplication::aboutToQuit, [&client]() { client.shutdown(); });
    client.refresh();
    view->show();
    const int result = application->exec();
    client.shutdown();
    return result;
}
