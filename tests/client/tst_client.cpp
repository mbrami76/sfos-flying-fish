// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003: the application's calls,
// recorded by a stand-in service on a private bus. Test data only.
#include <QtCore/QMutex>
#include <QtCore/QProcess>
#include <QtCore/QThread>
#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusError>
#include <QtDBus/QDBusVirtualObject>
#include <QtTest/QtTest>

#include "client.h"

using flyingfish::Client;

namespace {

const char kName[] = "it.michelebrami.sfos_flying_fish";
const char kPath[] = "/it/michelebrami/sfos_flying_fish";
const char kPassword[] = "abc-def-234";

QVariantMap stopped(const QString &reason = "none")
{
    QVariantMap map;
    map["running"] = false;
    map["password"] = QString();
    map["addresses"] = QStringList("192.0.2.1");
    map["connected"] = false;
    map["peer"] = QString();
    map["forceAscii"] = false;
    map["stopReason"] = reason;
    return map;
}

QVariantMap running(bool connected = false)
{
    QVariantMap map = stopped();
    map["running"] = true;
    map["password"] = QString(kPassword);
    map["connected"] = connected;
    if (connected) map["peer"] = QString("192.0.2.2");
    return map;
}

} // namespace

// Stands for the service, in a thread of its own so that a blocking call can be answered.
class Fake : public QDBusVirtualObject
{
    Q_OBJECT
public:
    Fake() : startOwns(true) {}

    QMutex lock;
    QStringList calls;
    QVariant reply;
    QString error; // of every call
    QString startError;
    bool startOwns; // the reply of Start

    void set(const QVariantMap &map) { QMutexLocker l(&lock); reply = map; }
    void fail(const QString &name) { QMutexLocker l(&lock); error = name; }
    QStringList taken() { QMutexLocker l(&lock); return calls; }
    int count(const QString &member) { return taken().count(member); }

    QString introspect(const QString &) const { return QString(); }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection)
    {
        QMutexLocker l(&lock);
        QString call = message.member();
        if (call == "SetForceAscii") call += message.arguments().value(0).toBool() ? " true" : " false";
        calls << call;
        if (!error.isEmpty()) connection.send(message.createErrorReply(error, "text of the service"));
        else if (message.member() == "Start" && !startError.isEmpty())
            connection.send(message.createErrorReply(startError, "text of the service"));
        else if (message.member() == "GetStatus") connection.send(message.createReply(QList<QVariant>() << reply));
        else if (message.member() == "Start") connection.send(message.createReply(QVariant(startOwns)));
        else connection.send(message.createReply());
        return true;
    }
};

class TestClient : public QObject
{
    Q_OBJECT

private:
    QProcess m_daemon;
    QString m_address;
    QThread m_thread;
    Fake *m_fake;
    Client *m_client;

    QDBusConnection fakeBus() { return QDBusConnection("fake"); }
    void changed() { fakeBus().send(QDBusMessage::createSignal(kPath, kName, "StatusChanged")); }
    // Waits until every call made so far was answered and handled.
    void settle() { QTest::qWait(150); }
    bool secretSet() const { return !m_client->secret().empty(); }
    void launch(const QVariantMap &status, bool shown = true)
    {
        m_fake->set(status);
        m_client->refresh();
        m_client->setShown(shown);
        settle();
    }

private slots:
    void initTestCase()
    {
        m_daemon.start("dbus-daemon", QStringList() << "--session" << "--nofork" << "--print-address=1");
        QVERIFY(m_daemon.waitForStarted());
        QVERIFY(m_daemon.waitForReadyRead());
        m_address = QString::fromLatin1(m_daemon.readLine()).trimmed();
        m_thread.start();
    }

    void cleanupTestCase()
    {
        m_thread.quit();
        m_thread.wait();
        m_daemon.kill();
        m_daemon.waitForFinished();
    }

    void init()
    {
        QDBusConnection bus = QDBusConnection::connectToBus(m_address, "fake");
        QVERIFY(bus.isConnected());
        m_fake = new Fake;
        m_fake->moveToThread(&m_thread);
        QVERIFY(bus.registerVirtualObject(kPath, m_fake));
        QVERIFY(bus.registerService(kName));
        m_client = new Client(QDBusConnection::connectToBus(m_address, "client"));
    }

    void cleanup()
    {
        delete m_client;
        fakeBus().unregisterService(kName);
        fakeBus().unregisterObject(kPath);
        QDBusConnection::disconnectFromBus("client");
        QDBusConnection::disconnectFromBus("fake");
        m_fake->deleteLater();
    }

    void launchStoppedOnlyReads()
    {
        launch(stopped());
        QVERIFY(m_client->known() && !m_client->running() && !secretSet());
        QVERIFY(m_client->urls().isEmpty());
        QCOMPARE(m_fake->count("Start"), 0);
        QCOMPARE(m_fake->count("Stop"), 0);
    }

    void launchRunningShowsPassword()
    {
        launch(running());
        QVERIFY(m_client->running() && secretSet());
        QCOMPARE(m_client->urls(), QStringList("https://192.0.2.1:8443"));
        QCOMPARE(m_fake->count("Start"), 0);
        m_client->start(); // a server that runs needs none
        settle();
        QCOMPARE(m_fake->count("Start"), 0);
    }

    void signalsNeverStart()
    {
        launch(running());
        QSignalSpy changes(m_client, SIGNAL(changed()));
        foreach (const char *reason, QList<const char *>() << "none" << "requested" << "too-many-failures"
                                                          << "shutting-down" << "something") {
            m_fake->set(stopped(reason));
            changed();
            settle();
            QVERIFY(!m_client->running() && !secretSet());
        }
        QCOMPARE(m_client->stopText(), int(flyingfish::appview::StopOther));
        QVERIFY(changes.count() >= 5);
        QCOMPARE(m_fake->count("Start"), 0);
    }

    void errorAndRetryOnlyRead()
    {
        launch(running());
        m_fake->fail("org.freedesktop.DBus.Error.AccessDenied");
        changed();
        settle();
        QCOMPARE(m_client->problem(), int(Client::Denied));
        QVERIFY(!secretSet());
        QVERIFY(m_client->running()); // last known, so that Stop stays offered
        m_fake->fail("org.freedesktop.DBus.Error.NoReply");
        m_client->retry();
        settle();
        QCOMPARE(m_client->problem(), int(Client::TimedOut));
        m_fake->fail("org.freedesktop.DBus.Error.ServiceUnknown");
        m_client->retry();
        settle();
        QCOMPARE(m_client->problem(), int(Client::Unavailable));
        m_fake->fail(QString());
        m_client->retry();
        settle();
        QCOMPARE(m_client->problem(), int(Client::NoProblem));
        QVERIFY(secretSet());
        QCOMPARE(m_fake->count("Start"), 0);
        QCOMPARE(m_fake->count("Stop"), 0);
    }

    void startOnlyOnPress()
    {
        launch(stopped());
        m_client->start();
        m_client->start(); // a second press while the first is on its way
        settle();
        QCOMPARE(m_fake->count("Start"), 1);
    }

    void failedStartIsNotRepeated()
    {
        launch(stopped());
        {
            QMutexLocker l(&m_fake->lock);
            m_fake->startError = "it.michelebrami.sfos_flying_fish.Error.StartFailed";
        }
        m_client->start();
        settle();
        QCOMPARE(m_client->problem(), int(Client::StartFailed));
        changed();
        m_client->retry();
        m_client->setShown(false);
        m_client->setShown(true);
        settle();
        QCOMPARE(m_fake->count("Start"), 1);
    }

    void backgroundDropsPassword()
    {
        launch(running());
        QSignalSpy secrets(m_client, SIGNAL(secretChanged()));
        m_client->setShown(false);
        QVERIFY(!secretSet());
        QVERIFY(secrets.count() >= 1);
        changed(); // read again in the background, without keeping the password
        settle();
        QVERIFY(!secretSet() && m_client->running());
        const int reads = m_fake->count("GetStatus");
        m_client->setShown(true);
        settle();
        QCOMPARE(m_fake->count("GetStatus"), reads + 1);
        QVERIFY(secretSet());
        QCOMPARE(m_fake->count("Start"), 0);
    }

    void restartOfService()
    {
        launch(running(true));
        m_fake->set(stopped());
        const int reads = m_fake->count("GetStatus");
        fakeBus().unregisterService(kName);
        settle();
        QVERIFY(!m_client->running() && !m_client->connected() && !secretSet());
        QCOMPARE(m_fake->count("GetStatus"), reads); // no call that would start the service again
        QVERIFY(fakeBus().registerService(kName));
        settle();
        QCOMPARE(m_fake->count("GetStatus"), reads + 1);
        QCOMPARE(m_fake->count("Start"), 0);
    }

    void noticesOfAPc()
    {
        QSignalSpy connected(m_client, SIGNAL(pcConnected(QString)));
        QSignalSpy gone(m_client, SIGNAL(pcDisconnected()));
        QSignalSpy closed(m_client, SIGNAL(noticeClosed()));
        launch(running(), false); // also while in the background
        m_fake->set(running(true));
        changed();
        settle();
        QCOMPARE(connected.count(), 1);
        QCOMPARE(connected.at(0).at(0).toString(), QString("192.0.2.2"));
        m_fake->set(running(false));
        changed();
        settle();
        QCOMPARE(gone.count(), 1);
        m_fake->set(stopped());
        changed();
        settle();
        QCOMPARE(closed.count(), 1);
    }

    void hostileValues()
    {
        const QString markup = "<a href=\"http://192.0.2.9\">x</a>";
        QVariantMap map = running(true);
        map["password"] = markup;
        map["peer"] = markup;
        map["fingerprint"] = QString(1 << 20, 'A');
        map["stopReason"] = QString("\x01\x1b[2J");
        map["addresses"] = QStringList() << markup << QString(100000, '1') << "192.0.2.1\r\n" << "2001:db8::5";
        launch(map);
        QVERIFY(m_client->running() && m_client->connected() && !secretSet());
        QCOMPARE(m_client->peer(), QString());
        QCOMPARE(m_client->shortFingerprint(), QString());
        QCOMPARE(m_client->urls(), QStringList("https://[2001:db8::5]:8443"));

        map.clear(); // wrong types
        map["running"] = QString("true");
        map["password"] = 5;
        map["addresses"] = QString("192.0.2.1");
        map["connected"] = 1;
        map["forceAscii"] = QString("true");
        map["stopReason"] = true;
        map["peer"] = QStringList("x");
        m_fake->set(map);
        changed();
        settle();
        QVERIFY(!m_client->running() && !m_client->connected() && !m_client->forceAscii() && !secretSet());
        QCOMPARE(m_client->problem(), int(Client::NoProblem));

        m_fake->set(QVariantMap()); // missing keys
        changed();
        settle();
        QVERIFY(!m_client->running() && m_client->urls().isEmpty());

        {
            QMutexLocker l(&m_fake->lock);
            m_fake->reply = QString("not a map");
        }
        changed();
        settle();
        QCOMPARE(m_client->problem(), int(Client::Failed));
        QCOMPARE(m_fake->count("Start"), 0);
    }

    void forceAsciiIsTheRealState()
    {
        launch(stopped());
        m_client->setForceAscii(true);
        settle();
        QCOMPARE(m_fake->count("SetForceAscii true"), 1);
        QVERIFY(!m_client->forceAscii()); // the service still says no
        QVariantMap map = stopped();
        map["forceAscii"] = true;
        m_fake->set(map);
        changed();
        settle();
        QVERIFY(m_client->forceAscii());
    }

    // The stand-in says running after a Start, as the service would.
    void startRun()
    {
        launch(stopped());
        m_client->start();
        m_fake->set(running());
        changed();
        settle();
    }

    void stopAtTheEndOfAnOwnRun()
    {
        startRun();
        m_client->shutdown();
        QCOMPARE(m_fake->count("Stop"), 1); // answered when shutdown() returns
        QVERIFY(!secretSet());
        m_client->shutdown();
        m_client->start();
        settle();
        QCOMPARE(m_fake->count("Stop"), 1);
        QCOMPARE(m_fake->count("Start"), 1);
    }

    void noStopForARunFoundRunning()
    {
        launch(running());
        m_client->shutdown();
        QCOMPARE(m_fake->count("Stop"), 0);
        QVERIFY(!secretSet());
    }

    void noStopWhenTheStartDidNotTakeTheRun()
    {
        {
            QMutexLocker l(&m_fake->lock);
            m_fake->startOwns = false; // another caller was first
        }
        startRun();
        m_client->shutdown();
        QCOMPARE(m_fake->count("Stop"), 0);
    }

    void noStopForALaterRun()
    {
        startRun();
        m_fake->set(stopped());
        changed();
        settle();
        m_fake->set(running()); // started by someone else
        changed();
        settle();
        m_client->shutdown();
        QCOMPARE(m_fake->count("Stop"), 0);
    }

    void noStopAfterARestartOfTheService()
    {
        startRun();
        fakeBus().unregisterService(kName);
        settle();
        QVERIFY(fakeBus().registerService(kName));
        settle();
        m_client->shutdown();
        QCOMPARE(m_fake->count("Stop"), 0);
    }

    // The service ends the run of a caller that left; a Stop could hit another one's.
    void noStopWhileTheStartIsOnItsWay()
    {
        launch(stopped());
        m_client->start();
        m_client->shutdown();
        settle();
        QCOMPARE(m_fake->count("Stop"), 0);
    }

    void endWithoutService()
    {
        launch(stopped());
        fakeBus().unregisterService(kName);
        QElapsedTimer timer;
        timer.start();
        m_client->shutdown();
        QVERIFY(timer.elapsed() < 1500);
    }
};

QTEST_GUILESS_MAIN(TestClient)
#include "tst_client.moc"
