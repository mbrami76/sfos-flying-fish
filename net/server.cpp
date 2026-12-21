// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-001, REQ-SEC-004, REQ-SEC-006, REQ-CONN-001, REQ-CONN-002, REQ-COMP-001
#include "server.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QSocketNotifier>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <openssl/err.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "protocol.h"

using namespace flyingfish;
using namespace flyingfish::net;
using protocol::LogEvent;
using protocol::PeerAddress;

namespace {

const uint16_t kPort = 8443;
const size_t kMaxClientBacklog = 4 * 1024 * 1024; // two of the largest frames
const size_t kMaxLinkBacklog = 1024 * 1024;
const int kReadsPerWakeup = 16;                   // no connection starves the others

bool toAddress(const sockaddr *s, NetAddress *out, unsigned *scope)
{
    if (!s) return false;
    if (s->sa_family == AF_INET) {
        *out = NetAddress::fromBytes(false, &reinterpret_cast<const sockaddr_in *>(s)->sin_addr);
        if (scope) *scope = 0;
        return true;
    }
    if (s->sa_family == AF_INET6) {
        const sockaddr_in6 *in = reinterpret_cast<const sockaddr_in6 *>(s);
        *out = NetAddress::fromBytes(true, &in->sin6_addr);
        if (scope) *scope = in->sin6_scope_id;
        return true;
    }
    return false;
}

PeerAddress peerOf(const NetAddress &address)
{
    const std::string text = address.text();
    PeerAddress peer;
    PeerAddress::parse(reinterpret_cast<const uint8_t *>(text.data()), text.size(), &peer);
    return peer;
}

int listenOn(const NetAddress &address, unsigned scope)
{
    const int fd = socket(address.v6 ? AF_INET6 : AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    const int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_storage storage;
    std::memset(&storage, 0, sizeof storage);
    socklen_t length;
    if (address.v6) {
        setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof on);
        sockaddr_in6 *in = reinterpret_cast<sockaddr_in6 *>(&storage);
        in->sin6_family = AF_INET6;
        in->sin6_port = htons(kPort);
        in->sin6_scope_id = scope;
        std::memcpy(&in->sin6_addr, address.bytes, 16);
        length = sizeof *in;
    } else {
        sockaddr_in *in = reinterpret_cast<sockaddr_in *>(&storage);
        in->sin_family = AF_INET;
        in->sin_port = htons(kPort);
        std::memcpy(&in->sin_addr, address.bytes, 4);
        length = sizeof *in;
    }
    if (bind(fd, reinterpret_cast<sockaddr *>(&storage), length) != 0 || listen(fd, 16) != 0) {
        const int error = errno;
        ::close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

// REQ-SEC-002: the phone itself, the Android container included when it connects from one of
// these addresses, gets no connection.
bool isOwnAddress(const NetAddress &address)
{
    if (address.isLoopback()) return true;
    ifaddrs *list = 0;
    if (getifaddrs(&list) != 0) return true;
    bool own = false;
    for (ifaddrs *i = list; i && !own; i = i->ifa_next) {
        NetAddress mine;
        own = toAddress(i->ifa_addr, &mine, 0) && mine == address;
    }
    freeifaddrs(list);
    return own;
}

void dropNotifier(QSocketNotifier *&notifier)
{
    if (!notifier) return;
    notifier->setEnabled(false);
    notifier->deleteLater(); // it may be the one that is being served
    notifier = 0;
}

} // namespace

struct Server::Client {
    enum Stage { Tls, Http, Socket };
    int fd;
    SSL *ssl;
    QSocketNotifier *read;
    QSocketNotifier *write;
    NetAddress local;
    PeerAddress peer;
    Stage stage;
    std::unique_ptr<HttpParser> request;
    FrameParser frames;
    std::string out;
    bool wantWrite; // TLS is waiting for the socket to take bytes
    bool closing;   // write out, then only discard what still arrives
    bool shut;
    bool gone;

    Client(int fd_, SSL *ssl_)
        : fd(fd_), ssl(ssl_), read(0), write(0), stage(Tls), request(new HttpParser),
          frames(protocol::kMaxPageToHelperMessage), wantWrite(false), closing(false), shut(false),
          gone(false) {}
    ~Client()
    {
        dropNotifier(read);
        dropNotifier(write);
        SSL_free(ssl);
        ::close(fd);
    }
};

Server::Server(const Settings &settings, SSL_CTX *tls, const std::vector<Page> &pages)
    : m_settings(settings), m_tls(tls), m_pages(pages), m_sessions(*this), m_lastScan(0), m_link(-1),
      m_listened(false), m_failed(false), m_linkDrop(false), m_linkPeerReported(false), m_linkRead(0), m_linkWrite(0)
{
}

Server::~Server() {}

uint64_t Server::now() const
{
    // Time asleep counts, so that a session does not outlive a suspended phone.
    timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return uint64_t(t.tv_sec) * 1000 + uint64_t(t.tv_nsec) / 1000000;
}

bool Server::start()
{
    log(LogEvent::ServerStarted, 0, 0, 0);
    // The addresses are served only while the link is up: connectLink() opens them.
    connectLink();
    m_lastScan = now();
    connect(&m_timer, &QTimer::timeout, this, [this]() { tick(); });
    m_timer.start(200);
    return !m_failed;
}

void Server::tick()
{
    const uint64_t t = now();
    if (t - m_lastScan >= 1000) {
        m_lastScan = t;
        if (m_link < 0) connectLink();
        else updateListeners(false);
    }
    m_sessions.tick(t);
    for (unsigned i = 0; i < kMaxConnections; ++i)
        if (m_clients[i]) flush(*m_clients[i]);
    reap();
}

// REQ-CONN-001, REQ-CONN-002: one socket per address of the named interfaces, following the
// cable and the network. A wildcard or loopback address is never used.
bool Server::updateListeners(bool starting)
{
    ifaddrs *list = 0;
    if (getifaddrs(&list) != 0) return !starting;
    std::vector<std::pair<NetAddress, unsigned> > wanted;
    for (ifaddrs *i = list; i; i = i->ifa_next) {
        NetAddress address;
        unsigned scope = 0;
        if (!(i->ifa_flags & IFF_UP) || !toAddress(i->ifa_addr, &address, &scope)) continue;
        if (address.isLoopback() || address.isUnspecified()) continue;
        if (std::find(m_settings.interfaces.begin(), m_settings.interfaces.end(), i->ifa_name)
            == m_settings.interfaces.end())
            continue;
        wanted.push_back(std::make_pair(address, scope));
    }
    freeifaddrs(list);

    for (size_t i = 0; i < m_listeners.size();) {
        Listener &l = m_listeners[i];
        if (std::find(wanted.begin(), wanted.end(), std::make_pair(l.address, l.scope)) != wanted.end()) {
            ++i;
            continue;
        }
        for (unsigned id = 0; id < kMaxConnections; ++id) {
            Client *c = m_clients[id].get();
            if (c && c->local == l.address) {
                m_sessions.end(int(id), CloseGoingAway, now());
                flush(*c);
                c->gone = true;
            }
        }
        const PeerAddress address = peerOf(l.address);
        log(LogEvent::ListenRemoved, &address, kPort, 0);
        dropNotifier(l.notifier);
        ::close(l.fd);
        m_listeners.erase(m_listeners.begin() + long(i));
    }

    for (size_t w = 0; w < wanted.size(); ++w) {
        bool there = false;
        for (size_t i = 0; i < m_listeners.size(); ++i)
            there = there || (m_listeners[i].address == wanted[w].first && m_listeners[i].scope == wanted[w].second);
        if (there) continue;
        const int fd = listenOn(wanted[w].first, wanted[w].second);
        if (fd < 0) {
            // A new IPv6 address cannot be bound until it is checked: tried again later.
            if (starting && errno != EADDRNOTAVAIL) return false;
            continue;
        }
        Listener l = {fd, wanted[w].first, wanted[w].second, new QSocketNotifier(fd, QSocketNotifier::Read, this)};
        connect(l.notifier, &QSocketNotifier::activated, this, [this, fd]() { acceptFrom(fd); });
        m_listeners.push_back(l);
        const PeerAddress address = peerOf(l.address);
        log(LogEvent::ListenAdded, &address, kPort, 0);
    }
    reap();
    return true;
}

void Server::acceptFrom(int listener)
{
    for (int n = 0; n < kReadsPerWakeup; ++n) {
        sockaddr_storage from, to;
        socklen_t length = sizeof from;
        const int fd = accept4(listener, reinterpret_cast<sockaddr *>(&from), &length, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) break;
        NetAddress remote, local;
        length = sizeof to;
        if (!toAddress(reinterpret_cast<sockaddr *>(&from), &remote, 0)
            || getsockname(fd, reinterpret_cast<sockaddr *>(&to), &length) != 0
            || !toAddress(reinterpret_cast<sockaddr *>(&to), &local, 0)) {
            ::close(fd);
            continue;
        }
        const PeerAddress peer = peerOf(remote);
        if (isOwnAddress(remote)) {
            log(LogEvent::ConnectionRefused, &peer, RefusedOwnAddress, 0);
            ::close(fd);
            continue;
        }
        const int id = m_sessions.accept(peer, now());
        if (id < 0) {
            ::close(fd);
            continue;
        }
        const int on = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        SSL *ssl = SSL_new(m_tls);
        if (!ssl || SSL_set_fd(ssl, fd) != 1) {
            SSL_free(ssl);
            ::close(fd);
            m_sessions.closed(id, now());
            continue;
        }
        SSL_set_accept_state(ssl);
        m_clients[id].reset(new Client(fd, ssl));
        Client &c = *m_clients[id];
        c.local = local;
        c.peer = peer;
        c.read = new QSocketNotifier(fd, QSocketNotifier::Read, this);
        c.write = new QSocketNotifier(fd, QSocketNotifier::Write, this);
        c.write->setEnabled(false);
        connect(c.read, &QSocketNotifier::activated, this, [this, id]() { serve(id, true); });
        connect(c.write, &QSocketNotifier::activated, this, [this, id]() { serve(id, false); });
    }
}

void Server::serve(int id, bool readable)
{
    Client *c = m_clients[id].get();
    if (!c || c->gone) return;
    if (c->stage == Client::Tls) {
        handshake(*c);
    } else {
        flush(*c);
    }
    if (!c->gone && c->stage != Client::Tls && readable) readClient(id);
    if (!c->gone) flush(*c);
    reap();
}

void Server::handshake(Client &c)
{
    ERR_clear_error();
    const int result = SSL_accept(c.ssl);
    c.wantWrite = false;
    if (result == 1) {
        c.stage = Client::Http;
    } else {
        const int error = SSL_get_error(c.ssl, result);
        if (error == SSL_ERROR_WANT_WRITE) {
            c.wantWrite = true;
        } else if (error != SSL_ERROR_WANT_READ) {
            log(LogEvent::TlsFailed, &c.peer, 0, 0);
            c.gone = true;
        }
    }
    watch(c);
}

void Server::readClient(int id)
{
    Client &c = *m_clients[id];
    uint8_t buffer[4096];
    for (int n = 0; !c.gone; ++n) {
        if (c.closing) {
            // Read away what is on the way, so that closing does not destroy the answer.
            const ssize_t got = recv(c.fd, buffer, sizeof buffer, 0);
            if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) c.gone = true;
            return;
        }
        if (n >= kReadsPerWakeup) {
            // Bytes already decrypted raise no further signal.
            if (SSL_pending(c.ssl)) QTimer::singleShot(0, this, [this, id]() { serve(id, true); });
            return;
        }
        ERR_clear_error();
        const int got = SSL_read(c.ssl, buffer, sizeof buffer);
        if (got <= 0) {
            const int error = SSL_get_error(c.ssl, got);
            if (error != SSL_ERROR_WANT_READ && error != SSL_ERROR_WANT_WRITE) c.gone = true;
            return;
        }
        takeBytes(id, buffer, size_t(got));
    }
}

void Server::takeBytes(int id, const uint8_t *data, size_t size)
{
    Client &c = *m_clients[id];
    size_t used = 0;
    if (c.stage == Client::Http) {
        const HttpParser::Result result = c.request->push(data, size, &used);
        if (result == HttpParser::NeedMore) return;
        // Bytes behind the request: pipelining is refused.
        if (result == HttpParser::Bad || used != size || SSL_pending(c.ssl)) {
            log(LogEvent::ConnectionRefused, &c.peer, RefusedRequest, 0);
            m_sessions.end(id, 0, now());
            return;
        }
        takeRequest(id);
        return;
    }
    while (used < size && !c.closing && !c.gone) {
        c.frames.setLimit(m_sessions.pageLimit(id));
        size_t taken = 0;
        const FrameParser::Result result = c.frames.push(data + used, size - used, &taken);
        used += taken;
        if (result == FrameParser::NeedMore) continue;
        if (result == FrameParser::Error) {
            log(LogEvent::ConnectionRefused, &c.peer, RefusedWebSocket, 0);
            m_sessions.end(id, c.frames.errorCode(), now());
            return;
        }
        switch (c.frames.opcode()) {
        case OpBinary:
            m_sessions.message(id, c.frames.payload(), c.frames.size(), now());
            break;
        case OpPing:
            queue(c, serverFrame(OpPong, c.frames.payload(), c.frames.size()));
            break;
        case OpPong:
            m_sessions.pong(id);
            break;
        default: // close: answered with the same code
            m_sessions.end(id, c.frames.size() ? (c.frames.payload()[0] << 8) | c.frames.payload()[1]
                                               : CloseNormal, now());
            break;
        }
    }
}

void Server::takeRequest(int id)
{
    Client &c = *m_clients[id];
    const HttpRequest &r = c.request->request();
    std::vector<NetAddress> hosts;
    for (size_t i = 0; i < m_listeners.size(); ++i) hosts.push_back(m_listeners[i].address);
    Resource resource;
    const Answer answer = route(r, hosts, kPort, &resource);
    const bool head = r.method == "HEAD";
    switch (answer) {
    case Answer::Upgrade:
        queue(c, upgradeResponse(r.wsKey));
        c.stage = Client::Socket;
        c.request.reset();
        m_sessions.upgraded(id, now());
        return;
    case Answer::Page:
        if (resource == Resource::Favicon) {
            queue(c, responseHead(204, 0, 0));
        } else {
            const Page &page = m_pages[size_t(resource)];
            queue(c, responseHead(200, page.contentType, page.body.size()) + (head ? std::string() : page.body));
        }
        break;
    case Answer::NotFound:
        queue(c, responseHead(404, 0, 0));
        break;
    case Answer::BadMethod:
        queue(c, responseHead(405, 0, 0));
        break;
    case Answer::Misdirected:
        queue(c, misdirectedResponse(head));
        log(LogEvent::ConnectionRefused, &c.peer, RefusedHandshake, 0);
        break;
    case Answer::Close:
        log(LogEvent::ConnectionRefused, &c.peer, RefusedHandshake, 0);
        break;
    }
    m_sessions.end(id, 0, now());
}

void Server::queue(Client &c, const std::string &bytes)
{
    if (c.gone) return;
    if (c.out.size() + bytes.size() > kMaxClientBacklog) {
        c.gone = true; // it does not take what it is sent
        return;
    }
    c.out += bytes;
}

void Server::flush(Client &c)
{
    if (c.gone || c.stage == Client::Tls) return;
    c.wantWrite = false;
    size_t sent = 0;
    while (sent < c.out.size()) {
        ERR_clear_error();
        const int n = SSL_write(c.ssl, c.out.data() + sent, int(c.out.size() - sent));
        if (n > 0) {
            sent += size_t(n);
            continue;
        }
        const int error = SSL_get_error(c.ssl, n);
        if (error == SSL_ERROR_WANT_WRITE) c.wantWrite = true;
        else if (error != SSL_ERROR_WANT_READ) c.gone = true;
        break;
    }
    c.out.erase(0, sent);
    if (c.closing && c.out.empty() && !c.shut && !c.gone) {
        c.shut = true;
        SSL_shutdown(c.ssl);
        shutdown(c.fd, SHUT_WR);
    }
    watch(c);
}

void Server::watch(Client &c) { c.write->setEnabled(!c.gone && c.wantWrite); }

void Server::toPage(int id, const uint8_t *data, size_t size)
{
    Client *c = m_clients[id].get();
    if (!c || c->closing) return;
    queue(*c, serverFrame(OpBinary, data, size));
    flush(*c);
}

void Server::ping(int id)
{
    Client *c = m_clients[id].get();
    if (!c || c->closing) return;
    queue(*c, serverFrame(OpPing, 0, 0));
    flush(*c);
}

void Server::close(int id, int code)
{
    Client *c = m_clients[id].get();
    if (!c) return;
    if (code && c->stage == Client::Socket) {
        const uint8_t payload[2] = {uint8_t(code >> 8), uint8_t(code)};
        queue(*c, serverFrame(OpClose, payload, sizeof payload));
    }
    c->closing = true;
    // Before the handshake is done there is nothing to write out.
    if (c->stage == Client::Tls) c->gone = true;
    flush(*c);
}

void Server::abort(int id)
{
    if (m_clients[id]) m_clients[id]->gone = true;
}

// REQ-SEC-006: helper is accepted only with the expected user and group.
void Server::connectLink()
{
    sockaddr_un address;
    std::memset(&address, 0, sizeof address);
    address.sun_family = AF_UNIX;
    if (m_settings.linkSocket.size() >= sizeof address.sun_path) return;
    std::memcpy(address.sun_path, m_settings.linkSocket.c_str(), m_settings.linkSocket.size());
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    if (::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0) {
        ::close(fd);
        return;
    }
    ucred peer;
    socklen_t length = sizeof peer;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0
        || peer.uid != m_settings.helperUid || peer.gid != m_settings.helperGid) {
        if (!m_linkPeerReported) log(LogEvent::ConnectionRefused, 0, RefusedLinkPeer, 0);
        m_linkPeerReported = true;
        ::close(fd);
        return;
    }
    m_linkPeerReported = false;
    m_link = fd;
    m_linkDrop = false;
    m_linkOut.clear();
    m_reader.reset(new protocol::RecordReader(protocol::kMaxHelperToPageMessage));
    if (!m_reader->ok()) {
        closeLink();
        return;
    }
    m_linkRead = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    m_linkWrite = new QSocketNotifier(fd, QSocketNotifier::Write, this);
    m_linkWrite->setEnabled(false);
    connect(m_linkRead, &QSocketNotifier::activated, this, [this]() { readLink(); });
    connect(m_linkWrite, &QSocketNotifier::activated, this, [this]() { flushLink(); reap(); });
    log(LogEvent::LinkUp, 0, 0, 0);
    m_sessions.linkUp(now());
    // An address that cannot be listened on the first time ends the program; later ones are
    // tried again.
    if (!updateListeners(!m_listened)) {
        m_failed = true;
        QCoreApplication::exit(1); // without effect before the event loop: start() tells then
    }
    m_listened = true;
    reap();
}

void Server::closeLink()
{
    if (m_link < 0) return;
    dropNotifier(m_linkRead);
    dropNotifier(m_linkWrite);
    ::close(m_link);
    m_link = -1;
    m_linkDrop = false;
    m_linkOut.clear();
    log(LogEvent::LinkDown, 0, 0, 0);
    m_sessions.linkDown(now());
    closeListeners();
}

// Nothing is served while there is nobody to check a password. Connections that are there are
// told so and end by themselves.
void Server::closeListeners()
{
    for (size_t i = 0; i < m_listeners.size(); ++i) {
        const PeerAddress address = peerOf(m_listeners[i].address);
        log(LogEvent::ListenRemoved, &address, kPort, 0);
        dropNotifier(m_listeners[i].notifier);
        ::close(m_listeners[i].fd);
    }
    m_listeners.clear();
}

void Server::dropLink() { m_linkDrop = true; }

void Server::readLink()
{
    static uint8_t buffer[65536];
    const ssize_t got = recv(m_link, buffer, sizeof buffer, 0);
    if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) m_linkDrop = true;
    for (size_t used = 0; !m_linkDrop && got > 0 && used < size_t(got);) {
        size_t taken = 0;
        const protocol::RecordResult result = m_reader->push(buffer + used, size_t(got) - used, &taken);
        used += taken;
        if (result == protocol::RecordResult::Record) {
            m_sessions.helperMessage(m_reader->message(), m_reader->size(), now());
        } else if (result != protocol::RecordResult::NeedMore) {
            log(LogEvent::RecordRejected, 0, 0, 0);
            m_linkDrop = true;
        }
    }
    reap();
}

void Server::toHelper(const uint8_t *data, size_t size)
{
    if (m_link < 0 || m_linkDrop) return;
    const size_t at = m_linkOut.size();
    if (at + size + 4 > kMaxLinkBacklog) {
        m_linkDrop = true;
        return;
    }
    m_linkOut.resize(at + size + 4);
    protocol::appendRecord(data, size, reinterpret_cast<uint8_t *>(&m_linkOut[at]), size + 4);
    flushLink();
}

void Server::flushLink()
{
    if (m_link < 0 || m_linkDrop) return;
    while (!m_linkOut.empty()) {
        const ssize_t n = send(m_link, m_linkOut.data(), m_linkOut.size(), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno != EAGAIN && errno != EINTR) m_linkDrop = true;
            break;
        }
        m_linkOut.erase(0, size_t(n));
    }
    m_linkWrite->setEnabled(!m_linkDrop && !m_linkOut.empty());
}

void Server::reap()
{
    if (m_linkDrop) closeLink();
    for (unsigned i = 0; i < kMaxConnections; ++i) {
        if (m_clients[i] && m_clients[i]->gone) {
            m_clients[i].reset();
            m_sessions.closed(int(i), now());
        }
    }
    if (m_linkDrop) closeLink();
}

void Server::log(LogEvent event, const PeerAddress *peer, uint32_t first, uint32_t second)
{
    char line[160];
    protocol::formatLogLine(event, peer, first, second, line, sizeof line);
    std::fprintf(stderr, "%s\n", line);
}
