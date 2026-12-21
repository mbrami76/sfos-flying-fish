// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006
#include "link.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "auth.h"
#include "protocol_limits.h"

namespace flyingfish {

namespace {

const size_t kMaxBacklog = 4 * 1024 * 1024; // two of the largest frames
const int kDrainMs = 500;

void dropNotifier(QSocketNotifier *&notifier)
{
    if (!notifier) return;
    notifier->setEnabled(false);
    notifier->deleteLater(); // it may be the one that is being served
    notifier = 0;
}

bool fill(sockaddr_un *address, const std::string &path)
{
    std::memset(address, 0, sizeof *address);
    address->sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof address->sun_path) return false;
    std::memcpy(address->sun_path, path.c_str(), path.size());
    return true;
}

bool fail(const char *what)
{
    std::fprintf(stderr, "link-socket-failed: %s: %s\n", what, std::strerror(errno));
    return false;
}

} // namespace

Link::Link(const Config &config, LinkOwner *owner, QObject *parent)
    : QObject(parent), m_config(config), m_owner(owner), m_listen(-1), m_fd(-1), m_dropped(false),
      m_listenNotifier(0), m_readNotifier(0), m_writeNotifier(0)
{
}

Link::~Link()
{
    close();
}

void Link::removeStale(const std::string &path)
{
    sockaddr_un address;
    struct stat st;
    if (!fill(&address, path) || lstat(path.c_str(), &st) != 0 || !S_ISSOCK(st.st_mode)) return;
    const int probe = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (probe < 0) return;
    if (::connect(probe, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0 && errno == ECONNREFUSED)
        unlink(path.c_str());
    ::close(probe);
}

bool Link::listen()
{
    close();
    sockaddr_un address;
    errno = ENAMETOOLONG;
    if (!fill(&address, m_config.path)) return fail("path");

    // A file left by an earlier run is replaced; anything else and a live server are not.
    struct stat st;
    if (lstat(m_config.path.c_str(), &st) == 0) {
        errno = EEXIST;
        if (!S_ISSOCK(st.st_mode)) return fail("not a socket");
        const int probe = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        const bool answered = probe >= 0
            && ::connect(probe, reinterpret_cast<sockaddr *>(&address), sizeof address) == 0;
        if (probe >= 0) ::close(probe);
        errno = EADDRINUSE;
        if (answered) return fail("in use");
        if (unlink(m_config.path.c_str()) != 0) return fail("remove");
    }

    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return fail("socket");
    // No moment with more than owner and group allowed.
    const mode_t before = umask(0117);
    const int bound = bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof address);
    umask(before);
    if (bound != 0) {
        ::close(fd);
        return fail("bind");
    }
    if ((m_config.group != gid_t(-1) && chown(m_config.path.c_str(), uid_t(-1), m_config.group) != 0)
        || chmod(m_config.path.c_str(), 0660) != 0 || ::listen(fd, 4) != 0) {
        const int error = errno;
        ::close(fd);
        unlink(m_config.path.c_str());
        errno = error;
        return fail("set up");
    }
    m_listen = fd;
    m_listenNotifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(m_listenNotifier, SIGNAL(activated(int)), this, SLOT(accept()));
    return true;
}

void Link::close()
{
    if (m_fd >= 0) {
        flushNow();
        closeConnection();
    }
    if (m_listen >= 0) {
        dropNotifier(m_listenNotifier);
        ::close(m_listen);
        m_listen = -1;
        unlink(m_config.path.c_str());
    }
}

void Link::closeConnection()
{
    dropNotifier(m_readNotifier);
    dropNotifier(m_writeNotifier);
    if (m_fd >= 0) ::close(m_fd);
    m_fd = -1;
    m_dropped = false;
    if (!m_out.empty()) auth::wipe(&m_out[0], m_out.size());
    m_out.clear();
}

void Link::accept()
{
    const int fd = accept4(m_listen, 0, 0, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) return;
    ucred peer;
    socklen_t length = sizeof peer;
    if (m_fd >= 0 || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0
        || peer.uid != m_config.netUid || peer.gid != m_config.netGid) {
        ::close(fd);
        m_owner->linkRefused();
        return;
    }
    m_reader.reset(new protocol::RecordReader(protocol::kMaxPageToHelperMessage));
    if (!m_reader->ok()) {
        ::close(fd);
        return;
    }
    m_fd = fd;
    m_readNotifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    m_writeNotifier = new QSocketNotifier(fd, QSocketNotifier::Write, this);
    m_writeNotifier->setEnabled(false);
    connect(m_readNotifier, SIGNAL(activated(int)), this, SLOT(read()));
    connect(m_writeNotifier, SIGNAL(activated(int)), this, SLOT(write()));
    m_owner->linkAccepted();
}

void Link::read()
{
    if (m_fd < 0) return;
    uint8_t buffer[4096];
    const ssize_t got = recv(m_fd, buffer, sizeof buffer, 0);
    if (got < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (got <= 0) {
        closeConnection();
        m_owner->linkLost();
        return;
    }
    // A call to the owner may stop the server or drop the connection.
    for (size_t used = 0; m_fd >= 0 && !m_dropped && used < size_t(got);) {
        m_reader->setLimit(m_owner->recordLimit());
        size_t taken = 0;
        const protocol::RecordResult result = m_reader->push(buffer + used, size_t(got) - used, &taken);
        used += taken;
        if (result == protocol::RecordResult::Record) {
            m_owner->linkRecord(m_reader->message(), m_reader->size());
            m_reader->wipe(); // it may have carried the password
        } else if (result != protocol::RecordResult::NeedMore) {
            m_owner->linkBadRecord(m_reader->announced());
            break;
        }
    }
    auth::wipe(buffer, sizeof buffer);
}

void Link::send(const uint8_t *data, size_t size)
{
    if (m_fd < 0 || m_dropped) return;
    const size_t at = m_out.size();
    if (at + size + 4 > kMaxBacklog) {
        drop(); // it does not take what it is sent
        return;
    }
    m_out.resize(at + size + 4);
    protocol::appendRecord(data, size, reinterpret_cast<uint8_t *>(&m_out[at]), size + 4);
    write();
}

void Link::write()
{
    if (m_fd < 0 || m_dropped) return;
    while (!m_out.empty()) {
        const ssize_t n = ::send(m_fd, m_out.data(), m_out.size(), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno != EAGAIN && errno != EINTR) {
                m_out.clear();
                drop();
                return;
            }
            break;
        }
        m_out.erase(0, size_t(n));
    }
    m_writeNotifier->setEnabled(!m_out.empty());
}

// The last messages of a session get a moment to leave.
void Link::flushNow()
{
    timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);
    while (!m_out.empty() && !m_dropped) {
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        const long passed = long(t.tv_sec - start.tv_sec) * 1000 + (t.tv_nsec - start.tv_nsec) / 1000000;
        pollfd p = { m_fd, POLLOUT, 0 };
        if (passed >= kDrainMs || poll(&p, 1, int(kDrainMs - passed)) <= 0) break;
        const ssize_t n = ::send(m_fd, m_out.data(), m_out.size(), MSG_NOSIGNAL);
        if (n < 0 && errno != EAGAIN && errno != EINTR) break;
        if (n > 0) m_out.erase(0, size_t(n));
    }
}

void Link::drop()
{
    if (m_fd < 0 || m_dropped) return;
    flushNow();
    m_dropped = true;
    m_writeNotifier->setEnabled(false);
    // The reader sees the end of the stream and closes.
    ::shutdown(m_fd, SHUT_RDWR);
}

} // namespace flyingfish
