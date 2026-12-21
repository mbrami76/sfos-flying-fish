// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001, REQ-SEC-003, REQ-SEC-006
// Usage: capture-emu [--scale 100|50] [--seconds N] [--ack auto|none|wrong|delay:MS]
//                    [--dump FILE] [--cycles N] [--max-bytes N] [--switch-after S --switch-to P]
// Exit status: 0 done, 3 refused by the compositor, 4 other failure, 2 usage.
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QSaveFile>
#include <QtCore/QStringList>

#include <grp.h>
#include <pwd.h>
#include <unistd.h>
#include <cstdio>
#include <vector>

#include "driver.h"

static double cpuSeconds()
{
    QFile f("/proc/self/stat");
    if (!f.open(QIODevice::ReadOnly)) return 0;
    const QByteArray s = f.readAll();
    const QList<QByteArray> v = s.mid(s.lastIndexOf(')') + 2).split(' ');
    if (v.size() < 13) return 0;
    return (v[11].toDouble() + v[12].toDouble()) / double(sysconf(_SC_CLK_TCK));
}

static long readKb(const char *key)
{
    QFile f("/proc/self/status");
    if (!f.open(QIODevice::ReadOnly)) return -1;
    foreach (const QByteArray &l, f.readAll().split('\n'))
        if (l.startsWith(key)) return l.mid(int(strlen(key)) + 1).trimmed().split(' ')[0].toLong();
    return -1;
}

static int countFds() { return QDir("/proc/self/fd").entryList(QDir::NoDotAndDotDot).size(); }

Driver::Driver(const Options &o, QObject *parent)
    : QObject(parent), m_o(o), m_frames(0), m_bytes(0), m_firstMs(-1), m_dumped(false), m_cycle(0), m_exit(0), m_cpu0(0)
{
    connect(&m_cap, SIGNAL(frameReady(quint32, int, int, QByteArray)), this, SLOT(onFrame(quint32, int, int, QByteArray)));
    connect(&m_cap, SIGNAL(failed(int)), this, SLOT(onFailed(int)));
    m_end.setSingleShot(true);
    connect(&m_end, SIGNAL(timeout()), this, SLOT(finish()));
}

void Driver::report(const char *what)
{
    std::printf("%s frames=%d bytes=%lld first_ms=%d cpu_s=%.2f wall_s=%.2f rss_kb=%ld fds=%d\n", what, m_frames, m_bytes,
                m_firstMs, cpuSeconds() - m_cpu0, m_clock.elapsed() / 1000.0, readKb("VmRSS"), countFds());
    std::fflush(stdout);
}

void Driver::run()
{
    // Show the rights this process really has.
    std::vector<gid_t> groups(64);
    const int n = getgroups(int(groups.size()), groups.data());
    const struct passwd *pw = getpwuid(getuid());
    const struct group *pg = getgrgid(getgid());
    std::printf("id: uid=%u(%s) gid=%u(%s) supplementary=", unsigned(getuid()), pw ? pw->pw_name : "?", unsigned(getgid()),
                pg ? pg->gr_name : "?");
    if (n == 0) std::printf("none");
    for (int i = 0; i < n; ++i) {
        const struct group *g = getgrgid(groups[size_t(i)]);
        std::printf("%s%u(%s)", i ? "," : "", unsigned(groups[size_t(i)]), g ? g->gr_name : "?");
    }
    std::printf("\n");
    std::fflush(stdout);

    if (m_o.maxBytes > 0) m_cap.setMaxJpegBytes(m_o.maxBytes);
    if (m_o.cycles > 0) { nextCycle(); return; }
    m_cap.setScale(m_o.scale);
    m_clock.start();
    m_cpu0 = cpuSeconds();
    if (!m_cap.start()) return; // failed() already ended the program
    std::printf("started\n");
    std::fflush(stdout);
    m_end.start(m_o.seconds * 1000);
    if (m_o.switchAfter > 0) QTimer::singleShot(m_o.switchAfter * 1000, this, SLOT(doSwitch()));
}

void Driver::doSwitch()
{
    std::printf("switch scale to %d at %lld ms, frames so far %d\n", m_o.switchTo, (long long)m_clock.elapsed(), m_frames);
    m_cap.setScale(m_o.switchTo);
}

void Driver::ack(quint32 number)
{
    if (m_o.ack == "none") return;
    if (m_o.ack == "wrong") { m_cap.acknowledge(number + 1); m_cap.acknowledge(0); return; }
    if (m_o.ack == "delay") {
        QTimer *t = new QTimer(this);
        t->setSingleShot(true);
        connect(t, &QTimer::timeout, this, [this, number, t]() { m_cap.acknowledge(number); t->deleteLater(); });
        t->start(m_o.ackDelayMs);
        return;
    }
    // Acknowledged twice: the second one must change nothing.
    m_cap.acknowledge(number);
    m_cap.acknowledge(number);
}

void Driver::onFrame(quint32 number, int width, int height, const QByteArray &jpeg)
{
    if (m_firstMs < 0) m_firstMs = int(m_clock.elapsed());
    ++m_frames;
    m_bytes += jpeg.size();
    const bool jpegOk = jpeg.size() >= 4 && uchar(jpeg[0]) == 0xFF && uchar(jpeg[1]) == 0xD8 && uchar(jpeg[jpeg.size() - 2]) == 0xFF &&
                        uchar(jpeg[jpeg.size() - 1]) == 0xD9;
    if (m_o.cycles == 0)
        std::printf("frame n=%u %dx%d bytes=%d at_ms=%lld jpeg=%s\n", number, width, height, jpeg.size(), (long long)m_clock.elapsed(),
                    jpegOk ? "ok" : "BAD");
    if (!m_o.dump.isEmpty() && !m_dumped) {
        m_dumped = true;
        QSaveFile f(m_o.dump);
        if (f.open(QIODevice::WriteOnly) && f.write(jpeg) == jpeg.size() && f.commit())
            QFile::setPermissions(m_o.dump, QFile::ReadOwner | QFile::WriteOwner);
    }
    ack(number);
    if (m_o.cycles > 0 && m_frames == 1) QTimer::singleShot(150, this, SLOT(nextCycle()));
}

void Driver::nextCycle()
{
    if (m_cycle > 0) {
        m_cap.stop();
        report("cycle-stopped");
    }
    if (m_cycle >= m_o.cycles) { QCoreApplication::exit(m_exit); return; }
    ++m_cycle;
    m_frames = 0;
    m_bytes = 0;
    m_firstMs = -1;
    m_clock.start();
    m_cpu0 = cpuSeconds();
    m_cap.setScale(m_cycle % 2 ? 100 : 50);
    std::printf("cycle %d start (scale %d)\n", m_cycle, m_cycle % 2 ? 100 : 50);
    if (!m_cap.start()) return;
}

void Driver::onFailed(int reason)
{
    std::printf("failed reason=%d\n", reason);
    std::fflush(stdout);
    QCoreApplication::exit(reason == flyingfish::Capture::NotPermitted ? 3 : 4);
}

void Driver::finish()
{
    report("summary");
    m_cap.stop();
    std::printf("stopped, active=%d fds=%d\n", m_cap.isActive() ? 1 : 0, countFds());
    QCoreApplication::exit(0);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    Options o;
    const QStringList a = app.arguments();
    for (int i = 1; i < a.size(); ++i) {
        const bool more = i + 1 < a.size();
        if (a[i] == "--scale" && more) o.scale = a[++i].toInt();
        else if (a[i] == "--seconds" && more) o.seconds = a[++i].toInt();
        else if (a[i] == "--ack" && more) {
            const QString v = a[++i];
            if (v.startsWith("delay:")) { o.ack = "delay"; o.ackDelayMs = v.mid(6).toInt(); }
            else o.ack = v;
        }
        else if (a[i] == "--dump" && more) o.dump = a[++i];
        else if (a[i] == "--cycles" && more) o.cycles = a[++i].toInt();
        else if (a[i] == "--max-bytes" && more) o.maxBytes = a[++i].toInt();
        else if (a[i] == "--switch-after" && more) o.switchAfter = a[++i].toInt();
        else if (a[i] == "--switch-to" && more) o.switchTo = a[++i].toInt();
        else { std::fprintf(stderr, "usage: see the head of main.cpp\n"); return 2; }
    }
    Driver d(o);
    QTimer::singleShot(0, &d, SLOT(run()));
    return app.exec();
}
