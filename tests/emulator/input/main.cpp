// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-SEC-003, REQ-SEC-006
// Usage: input-emu WIDTH HEIGHT PIPE
// One command per line, positions in pixels of the screen:
//   tap X Y | hold X Y MS | swipe X0 Y0 X1 Y1 MS | pinch X Y FROM TO MS
//   down C X Y | move C X Y | up C | cancel C
//   key N MODS | keydown N MODS | keyup N      (N and MODS: protocol values)
//   type TEXT | typefile FILE | release | refused | wait MS | quit
// Exit status: 0 quit, 3 refused, 4 failure, 2 usage.
#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QStringList>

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

// The protocol value that the module maps back to this pixel.
static int toProtocol(int pixel, int size)
{
    return size > 1 ? int((qint64(pixel) * 65535 + (size - 1) / 2) / (size - 1)) : 0;
}

Driver::Driver(int width, int height, int pipeFd, QObject *parent)
    : QObject(parent), m_width(width), m_height(height), m_fd(pipeFd), m_stepMs(16), m_typing(false)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, SIGNAL(timeout()), this, SLOT(next()));
    connect(&m_input, SIGNAL(ready()), this, SLOT(onReady()));
    connect(&m_input, SIGNAL(textDone()), this, SLOT(onTextDone()));
    connect(&m_input, SIGNAL(failed(int)), this, SLOT(onFailed(int)));
    connect(&m_input, SIGNAL(textRefused(int)), this, SLOT(onTextRefused(int)));
    m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
    connect(m_notifier, SIGNAL(activated(int)), this, SLOT(readPipe()));
}

void Driver::start()
{
    if (!m_input.open(m_width, m_height)) QCoreApplication::exit(3);
}

void Driver::onReady()
{
    std::printf("ready\n");
    next();
}

void Driver::onTextDone()
{
    std::printf("text done\n");
    m_typing = false;
    next();
}

void Driver::onTextRefused(int characters)
{
    std::printf("text refused chars=%d\n", characters);
    m_typing = false;
    next();
}

void Driver::onFailed(int reason)
{
    std::printf("failed reason=%d\n", reason);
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
    if (m_input.isReady() && !m_timer.isActive() && !m_typing) next();
}

bool Driver::touchPixel(int contact, int phase, int x, int y)
{
    return m_input.touch(contact, phase, toProtocol(x, m_width), toProtocol(y, m_height));
}

// Down, moves and up for one or two contacts that act together; from and to: x, y per contact.
void Driver::path(int contacts, const int *from, const int *to, int ms, int holdMs)
{
    const int moves = qMax(1, ms / m_stepMs);
    for (int c = 0; c < contacts; ++c) {
        const Step s = { c, TouchDown, from[2 * c], from[2 * c + 1] };
        m_steps.enqueue(s);
    }
    for (int i = 1; i <= moves; ++i) {
        for (int c = 0; c < contacts; ++c) {
            const Step s = { c, TouchMove, from[2 * c] + (to[2 * c] - from[2 * c]) * i / moves,
                             from[2 * c + 1] + (to[2 * c + 1] - from[2 * c + 1]) * i / moves };
            m_steps.enqueue(s);
        }
    }
    for (int i = 0; i < holdMs / m_stepMs; ++i) {
        const Step s = { 0, -1, 0, 0 }; // a pause
        m_steps.enqueue(s);
    }
    for (int c = 0; c < contacts; ++c) {
        const Step s = { c, TouchUp, to[2 * c], to[2 * c + 1] };
        m_steps.enqueue(s);
    }
}

void Driver::next()
{
    // A gesture in progress: one time step per call, all contacts of the step together.
    if (!m_steps.isEmpty()) {
        const int phase = m_steps.head().phase;
        do {
            const Step s = m_steps.dequeue();
            if (s.phase >= 0) touchPixel(s.contact, s.phase, s.x, s.y);
        } while (phase >= 0 && !m_steps.isEmpty() && m_steps.head().phase == phase && m_steps.head().contact > 0);
        m_timer.start(m_stepMs);
        return;
    }
    while (!m_lines.isEmpty() && !m_typing) {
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
    while (a.size() < 5) a << 0;

    bool ok = true;
    if (cmd == "tap" || cmd == "hold") {
        const int p[] = { a[0], a[1] };
        path(1, p, p, 1, cmd == "hold" ? a[2] : 48);
    } else if (cmd == "swipe") {
        const int from[] = { a[0], a[1] }, to[] = { a[2], a[3] };
        path(1, from, to, a[4], 0);
    } else if (cmd == "pinch") {
        const int from[] = { a[0] - a[2], a[1], a[0] + a[2], a[1] }, to[] = { a[0] - a[3], a[1], a[0] + a[3], a[1] };
        path(2, from, to, a[4], 0);
    } else if (cmd == "down" || cmd == "move") {
        ok = touchPixel(a[0], cmd == "down" ? TouchDown : TouchMove, a[1], a[2]);
    } else if (cmd == "up" || cmd == "cancel") {
        ok = m_input.touch(a[0], cmd == "up" ? TouchUp : TouchCancel, 0, 0);
    } else if (cmd == "key") {
        ok = m_input.key(a[0], KeyDownAction, a[1]) && m_input.key(a[0], KeyUpAction, a[1]);
    } else if (cmd == "keydown") {
        ok = m_input.key(a[0], KeyDownAction, a[1]);
    } else if (cmd == "keyup") {
        ok = m_input.key(a[0], KeyUpAction, 0);
    } else if (cmd == "type" || cmd == "typefile") {
        QByteArray text = rest;
        if (cmd == "typefile") {
            QFile f(QString::fromUtf8(rest));
            text = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
            if (text.endsWith('\n')) text.chop(1);
        }
        ok = m_input.typeAscii(text);
        m_typing = ok;
        std::printf("type bytes=%d accepted=%d\n", text.size(), int(ok));
        return !ok;
    } else if (cmd == "release") {
        m_input.releaseAll();
    } else if (cmd == "refused") {
        // Each of these has to be refused.
        std::printf("refused: contact11=%d x65536=%d up_without_down=%d key0=%d key14=%d mods8=%d utf8=%d control=%d long=%d\n",
                    !m_input.touch(11, TouchDown, 0, 0), !m_input.touch(0, TouchDown, 65536, 0),
                    !m_input.touch(0, TouchUp, 0, 0), !m_input.key(0, KeyDownAction, 0), !m_input.key(14, KeyDownAction, 0),
                    !m_input.key(KeyTab, KeyDownAction, 8), !m_input.typeAscii("a\xc3\xa9"), !m_input.typeAscii("a\nb"),
                    !m_input.typeAscii(QByteArray(4097, 'a')));
    } else if (cmd == "wait") {
        m_timer.start(a[0]);
        return false;
    } else if (cmd == "quit") {
        m_input.close();
        QCoreApplication::exit(0);
        return false;
    } else {
        ok = false;
    }
    std::printf("%s ok=%d\n", cmd.constData(), int(ok));
    if (m_steps.isEmpty()) return true;
    next();
    return false;
}

int main(int argc, char **argv)
{
    std::setvbuf(stdout, 0, _IOLBF, 0);
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() != 4) {
        std::fprintf(stderr, "usage: input-emu WIDTH HEIGHT PIPE\n");
        return 2;
    }
    // Read and write, so that the pipe does not end when a writer closes it.
    const int fd = ::open(QFile::encodeName(args[3]).constData(), O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        std::perror("pipe");
        return 2;
    }
    printIdentity();
    Driver driver(args[1].toInt(), args[2].toInt(), fd);
    QMetaObject::invokeMethod(&driver, "start", Qt::QueuedConnection);
    return app.exec();
}
