// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-003, REQ-SEC-006
// Usage: text-emu WIDTH HEIGHT PIPE
// One command per line, positions in pixels of the screen:
//   type TEXT | typefile FILE | force 0|1 | reset | idle | release | key N (protocol value)
//   down X Y | up | refused | wait MS | quit
// Only lengths, numbers and times are printed, never a text.
// Exit status: 0 quit, 3 refused, 2 usage.
#include <QtCore/QFile>
#include <QtCore/QStringList>
#include <QtGui/QGuiApplication>

#include <cstdio>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <unistd.h>
#include <vector>

#include "driver.h"
#include "protocol.h"

using namespace flyingfish::protocol;

static void printIdentity()
{
    // Show the rights this process really has.
    std::vector<gid_t> groups(64);
    const int n = getgroups(int(groups.size()), groups.data());
    const struct passwd *pw = getpwuid(getuid());
    const struct group *pg = getgrgid(getgid());
    std::printf("id: uid=%u(%s) gid=%u(%s) supplementary=", unsigned(getuid()), pw ? pw->pw_name : "?",
                unsigned(getgid()), pg ? pg->gr_name : "?");
    if (n == 0) std::printf("none");
    for (int i = 0; i < n; ++i) {
        const struct group *g = getgrgid(groups[size_t(i)]);
        std::printf("%s%u(%s)", i ? "," : "", unsigned(groups[size_t(i)]), g ? g->gr_name : "?");
    }
    std::printf("\n");
}

static int toProtocol(int pixel, int size)
{
    return size > 1 ? int((qint64(pixel) * 65535 + (size - 1) / 2) / (size - 1)) : 0;
}

Driver::Driver(int width, int height, int pipeFd, QObject *parent)
    : QObject(parent), m_width(width), m_height(height), m_fd(pipeFd), m_outstanding(0), m_idle(false),
      m_text(&m_input)
{
    m_clock.start();
    m_timer.setSingleShot(true);
    connect(&m_timer, SIGNAL(timeout()), this, SLOT(next()));
    connect(&m_input, SIGNAL(ready()), this, SLOT(onReady()));
    connect(&m_input, SIGNAL(failed(int)), this, SLOT(onFailed(int)));
    connect(&m_text, SIGNAL(done()), this, SLOT(onDone()));
    connect(&m_text, SIGNAL(modeChanged(int,int)), this, SLOT(onModeChanged(int,int)));
    connect(&m_text, SIGNAL(rejected(int)), this, SLOT(onRejected(int)));
    connect(&m_text, SIGNAL(failed(int)), this, SLOT(onFailed(int)));
    m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
    connect(m_notifier, SIGNAL(activated(int)), this, SLOT(readPipe()));
}

void Driver::say(const char *format, int first, int second)
{
    std::printf("%6lld ", static_cast<long long>(m_clock.elapsed()));
    std::printf(format, first, second);
    std::printf("\n");
}

void Driver::start()
{
    if (!m_input.open(m_width, m_height)) QCoreApplication::exit(3);
}

void Driver::onReady()
{
    say("ready");
    next();
}

void Driver::onDone()
{
    --m_outstanding;
    say("done request_ms=%d selections=%d", m_text.lastRequestMs(), m_text.selectionsSet());
    if (m_idle && m_outstanding == 0) {
        m_idle = false;
        next();
    }
}

void Driver::onModeChanged(int mode, int reason)
{
    say("mode=%d reason=%d", mode, reason);
}

void Driver::onRejected(int count)
{
    say("rejected=%d", count);
}

void Driver::onFailed(int reason)
{
    say("failed reason=%d", reason);
}

void Driver::readPipe()
{
    char chunk[4096];
    const ssize_t n = ::read(m_fd, chunk, sizeof chunk);
    if (n <= 0) return;
    m_buffer.append(chunk, int(n));
    int end;
    while ((end = m_buffer.indexOf('\n')) >= 0) {
        m_lines.enqueue(m_buffer.left(end));
        m_buffer.remove(0, end + 1);
    }
    if (m_input.isReady() && !m_timer.isActive() && !m_idle) next();
}

void Driver::next()
{
    while (!m_lines.isEmpty()) {
        if (!run(m_lines.dequeue())) return;
    }
}

// False when the command takes time and next() is called again later.
bool Driver::run(const QByteArray &line)
{
    const int space = line.indexOf(' ');
    const QByteArray cmd = space < 0 ? line : line.left(space);
    const QByteArray rest = space < 0 ? QByteArray() : line.mid(space + 1);
    QList<int> a;
    foreach (const QByteArray &part, rest.split(' '))
        a << part.toInt();
    while (a.size() < 2) a << 0;

    if (cmd == "type" || cmd == "typefile") {
        QByteArray text = rest;
        if (cmd == "typefile") {
            QFile f(QString::fromUtf8(rest));
            text = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
            if (text.endsWith('\n')) text.chop(1);
        }
        ++m_outstanding; // before the call: done() may come from within it
        const bool ok = m_text.type(text);
        if (!ok) --m_outstanding;
        say("type bytes=%d accepted=%d", text.size(), int(ok));
    } else if (cmd == "force") {
        m_text.setForceAscii(a[0] != 0);
    } else if (cmd == "reset") {
        m_text.resetPasteRefused();
    } else if (cmd == "idle") {
        if (m_outstanding > 0) {
            m_idle = true;
            return false;
        }
    } else if (cmd == "release") {
        m_text.releaseAll();
        m_outstanding = 0;
        say("released");
    } else if (cmd == "key") {
        const bool ok = m_input.key(a[0], KeyDownAction, 0) && m_input.key(a[0], KeyUpAction, 0);
        say("key %d ok=%d", a[0], int(ok));
    } else if (cmd == "down") {
        m_input.touch(0, TouchDown, toProtocol(a[0], m_width), toProtocol(a[1], m_height));
    } else if (cmd == "up") {
        m_input.touch(0, TouchUp, 0, 0);
    } else if (cmd == "refused") {
        // Each of these has to be refused as a whole.
        say("refused invalid: empty=%d control=%d", !m_text.type(QByteArray()), !m_text.type("a\nb"));
        say("refused invalid: c1=%d utf8=%d", !m_text.type("\xc2\x85"), !m_text.type("\xc3"));
        say("refused invalid: long=%d", !m_text.type(QByteArray(4097, 'a')));
        // One in work and eight waiting are taken, the next one is not.
        int accepted = 0;
        for (int i = 0; i < 10; ++i)
            if (m_text.type("q")) ++accepted;
        m_outstanding += accepted;
        say("queue: accepted=%d of %d", accepted, 10);
    } else if (cmd == "wait") {
        m_timer.start(a[0]);
        return false;
    } else if (cmd == "quit") {
        m_text.releaseAll();
        m_input.close();
        say("selections=%d", m_text.selectionsSet());
        QCoreApplication::exit(0);
        return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    std::setvbuf(stdout, 0, _IOLBF, 0);
    // Without a display a QGuiApplication cannot be made; the module then has to refuse.
    const bool display = flyingfish::Text::displayAvailable();
    QScopedPointer<QCoreApplication> app(display ? new QGuiApplication(argc, argv)
                                                 : new QCoreApplication(argc, argv));
    const QStringList args = app->arguments();
    if (args.size() != 4) {
        std::fprintf(stderr, "usage: text-emu WIDTH HEIGHT PIPE\n");
        return 2;
    }
    // Read and write, so that the pipe does not end when a writer closes it.
    const int fd = ::open(QFile::encodeName(args[3]).constData(), O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        std::perror("pipe");
        return 2;
    }
    printIdentity();
    std::printf("display=%d\n", int(display));
    Driver driver(args[1].toInt(), args[2].toInt(), fd);
    QMetaObject::invokeMethod(&driver, "start", Qt::QueuedConnection);
    return app->exec();
}
