// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006
#include "session.h"

#include <cstring>

#include "netaddress.h"
#include "protocol.h"
#include "websocket.h"

namespace flyingfish {
namespace net {

namespace {

// An IPv4 address of a dual-stack listener, carried as an IPv4-mapped IPv6 address: its first
// 8 bytes are always the same (the ::ffff:0:0/96 prefix), so it must never be grouped by them.
bool isV4Mapped(const NetAddress &a)
{
    static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    return a.v6 && std::memcmp(a.bytes, mapped, 12) == 0;
}

// REQ-SEC-006: an IPv6 host can own many addresses in the same /64 (privacy extensions among
// them), each a different exact string; grouping them keeps the per-peer limit meaningful for
// such a host, the way it already is for one with a single, fixed address. A real IPv4 address,
// mapped or not, is never grouped this way: it keeps exactly the identity it always had.
bool samePeerGroup(const protocol::PeerAddress &a, const protocol::PeerAddress &b)
{
    NetAddress na, nb;
    if (NetAddress::parse(a.text(), &na) && NetAddress::parse(b.text(), &nb) &&
        na.v6 && nb.v6 && !isV4Mapped(na) && !isV4Mapped(nb))
        return std::memcmp(na.bytes, nb.bytes, 8) == 0;
    return std::strcmp(a.text(), b.text()) == 0;
}

} // namespace

using protocol::Direction;
using protocol::LogEvent;
using protocol::Message;
using protocol::MsgType;
using protocol::State;

Sessions::Sessions(SessionActions &actions)
    : m_actions(actions), m_link(false), m_attempt(false), m_attemptId(-1), m_attemptDeadline(0),
      m_live(-1), m_stale(false), m_refusing(false)
{
    for (unsigned i = 0; i < kMaxConnections; ++i) m_connections[i].phase = Free;
}

bool Sessions::valid(int id) const
{
    return id >= 0 && id < int(kMaxConnections) && m_connections[id].phase != Free;
}

unsigned Sessions::count() const
{
    unsigned n = 0;
    for (unsigned i = 0; i < kMaxConnections; ++i)
        if (m_connections[i].phase != Free) ++n;
    return n;
}

int Sessions::accept(const protocol::PeerAddress &peer, uint64_t now)
{
    int free = -1;
    unsigned same = 0;
    for (unsigned i = 0; i < kMaxConnections; ++i) {
        const Connection &c = m_connections[i];
        if (c.phase == Free) {
            if (free < 0) free = int(i);
        } else if (samePeerGroup(c.peer, peer)) {
            ++same;
        }
    }
    if (free < 0 || same >= kMaxConnectionsPerPeer) {
        m_actions.log(LogEvent::ConnectionRefused, &peer,
                      free < 0 ? RefusedTotal : RefusedPerPeer, 0);
        return -1;
    }
    Connection &c = m_connections[free];
    c.phase = Handshake;
    c.peer = peer;
    c.deadline = now + kHandshakeTimeoutMs;
    c.lastPing = 0;
    c.pingPending = 0;
    c.upgraded = false;
    c.auth.clear();
    return free;
}

void Sessions::upgraded(int id, uint64_t now)
{
    if (!valid(id) || m_connections[id].phase != Handshake) return;
    Connection &c = m_connections[id];
    c.phase = Waiting;
    c.upgraded = true;
    c.deadline = now + kFirstAuthTimeoutMs;
    c.lastPing = now;
}

size_t Sessions::pageLimit(int id) const
{
    return protocol::maxMessageSize(Direction::PageToHelper,
                                    valid(id) && id == m_live ? State::Authenticated
                                                              : State::NotAuthenticated);
}

void Sessions::sendClientGone()
{
    const uint8_t gone = uint8_t(MsgType::ClientGone);
    if (m_link) m_actions.toHelper(&gone, 1);
    m_actions.log(LogEvent::ClientGone, 0, 0, 0);
}

void Sessions::sendBye(int id, int reason)
{
    const uint8_t bye[2] = {uint8_t(MsgType::Bye), uint8_t(reason)};
    m_actions.toPage(id, bye, sizeof bye);
}

void Sessions::sendBusy(int id, uint64_t now)
{
    const uint8_t busy[2] = {uint8_t(MsgType::AuthResult), uint8_t(protocol::AuthBusy)};
    m_actions.toPage(id, busy, sizeof busy);
    m_actions.log(LogEvent::AuthBusy, 0, 0, 0);
    close(id, CloseNormal, now);
}

// Ends a connection logically. An attempt at the privileged part stays open until it is
// answered: otherwise its late result could be taken for the result of the next one.
void Sessions::close(int id, int code, uint64_t now)
{
    if (!valid(id) || m_connections[id].phase == Closing) return;
    Connection &c = m_connections[id];
    c.phase = Closing;
    c.deadline = now + kCloseTimeoutMs;
    c.pingPending = 0;
    c.auth.clear();
    for (std::deque<int>::iterator it = m_queue.begin(); it != m_queue.end();) {
        if (*it == id) it = m_queue.erase(it);
        else ++it;
    }
    if (m_attemptId == id) m_attemptId = -1;
    const bool wasLive = m_live == id;
    if (wasLive) {
        m_live = -1;
        m_stale = true;
        sendClientGone();
    }
    m_actions.close(id, c.upgraded ? code : 0);
    if (wasLive) startNext(now);
}

void Sessions::end(int id, int code, uint64_t now) { close(id, code, now); }

void Sessions::closed(int id, uint64_t now)
{
    if (!valid(id)) return;
    close(id, 0, now);
    m_connections[id].phase = Free;
}

void Sessions::startNext(uint64_t now)
{
    while (m_link && !m_attempt && m_live < 0 && !m_queue.empty()) {
        const int id = m_queue.front();
        m_queue.pop_front();
        Connection &c = m_connections[id];
        if (c.phase != Queued) continue;
        uint8_t wire[3 + protocol::kMaxPeerAddressBytes];
        Message hello;
        hello.type = MsgType::ClientConnected;
        hello.data = reinterpret_cast<const uint8_t *>(c.peer.text());
        hello.size = std::strlen(c.peer.text());
        const size_t n = protocol::encode(hello, wire, sizeof wire);
        if (!n) {
            close(id, CloseGoingAway, now);
            continue;
        }
        m_actions.toHelper(wire, n);
        m_actions.toHelper(reinterpret_cast<const uint8_t *>(c.auth.data()), c.auth.size());
        m_actions.log(LogEvent::ClientConnected, &c.peer, 0, 0);
        c.auth.clear();
        c.phase = InFlight;
        m_attempt = true;
        m_attemptId = id;
        m_attemptDeadline = now + kAttemptTimeoutMs;
    }
}

void Sessions::finishAttempt(uint64_t now)
{
    m_attempt = false;
    m_attemptId = -1;
    startNext(now);
}

void Sessions::message(int id, const uint8_t *data, size_t size, uint64_t now)
{
    if (!valid(id)) return;
    Connection &c = m_connections[id];
    if (c.phase != Waiting && c.phase != Queued && c.phase != InFlight && c.phase != Live) return;
    Message m;
    const protocol::DecodeError error = protocol::decode(
        Direction::PageToHelper, c.phase == Live ? State::Authenticated : State::NotAuthenticated,
        data, size, &m);
    // Only one AUTH may be outstanding on a connection.
    if (error != protocol::DecodeError::Ok || c.phase == Queued || c.phase == InFlight) {
        m_actions.log(LogEvent::ProtocolError, 0, uint32_t(error), size ? data[0] : 0);
        sendBye(id, protocol::ByeProtocolError);
        close(id, CloseProtocol, now);
        return;
    }
    if (c.phase == Live) {
        m_actions.toHelper(data, size);
    } else if (!m_link) {
        sendBye(id, protocol::ByeShuttingDown);
        close(id, CloseGoingAway, now);
    } else if (m_live >= 0) {
        sendBusy(id, now);
    } else {
        c.auth.assign(reinterpret_cast<const char *>(data), size);
        c.phase = Queued;
        m_queue.push_back(id);
        startNext(now);
    }
}

void Sessions::pong(int id)
{
    if (valid(id)) m_connections[id].pingPending = 0;
}

void Sessions::linkUp(uint64_t now)
{
    m_link = true;
    m_stale = false;
    startNext(now);
}

void Sessions::linkDown(uint64_t now)
{
    if (!m_link) return;
    m_link = false;
    m_attempt = false;
    m_refusing = false;
    m_attemptId = -1;
    m_queue.clear();
    for (unsigned i = 0; i < kMaxConnections; ++i) {
        const Phase p = m_connections[i].phase;
        if (p == Queued || p == InFlight || p == Live) {
            sendBye(int(i), protocol::ByeShuttingDown);
            close(int(i), CloseGoingAway, now);
        }
    }
    m_stale = false;
}

void Sessions::helperMessage(const uint8_t *data, size_t size, uint64_t now)
{
    if (!m_link) return;
    Message m;
    // Messages of a session that just ended precede the next AUTH_RESULT in the stream.
    const bool stale = m_live < 0 && m_stale;
    protocol::DecodeError error = protocol::decode(
        Direction::HelperToNet, m_live >= 0 ? State::Authenticated : State::NotAuthenticated,
        data, size, &m);
    if (error == protocol::DecodeError::WrongState && stale
        && protocol::decode(Direction::HelperToNet, State::Authenticated, data, size, &m)
               == protocol::DecodeError::Ok)
        return;
    if (error != protocol::DecodeError::Ok
        || (m.type == MsgType::AuthResult && (!m_attempt || m_refusing))) {
        m_actions.log(LogEvent::ProtocolError, 0, uint32_t(error), size ? data[0] : 0);
        m_actions.dropLink();
        return;
    }
    // The CLOSE behind a refusal belongs to the refused login: only after it may the next one
    // be passed on, or it would end that one.
    if (m_refusing && m.type == MsgType::Close) {
        m_refusing = false;
        finishAttempt(now);
        return;
    }
    const int target = m_live >= 0 ? m_live : m_attemptId;
    switch (m.type) {
    case MsgType::AuthResult: {
        m_stale = false;
        const int id = m_attemptId;
        if (m.result == protocol::AuthOk) m_actions.log(LogEvent::AuthOk, 0, 0, 0);
        else if (m.result == protocol::AuthWrongPassword) m_actions.log(LogEvent::AuthWrongPassword, 0, 0, 0);
        else if (m.result == protocol::AuthRateLimited) m_actions.log(LogEvent::AuthRateLimited, 0, m.waitSeconds, 0);
        else if (m.result == protocol::AuthBusy) m_actions.log(LogEvent::AuthBusy, 0, 0, 0);
        else m_actions.log(LogEvent::AuthBadVersion, 0, protocol::kProtocolVersion, 0);
        if (m.result != protocol::AuthOk) {
            if (id >= 0) {
                m_actions.toPage(id, data, size);
                close(id, CloseNormal, now);
            }
            sendClientGone();
            m_refusing = true;
            m_attemptDeadline = now + kAttemptTimeoutMs;
        } else if (id < 0) {
            // The browser left while its attempt was being checked.
            m_stale = true;
            sendClientGone();
            finishAttempt(now);
        } else {
            m_attempt = false;
            m_attemptId = -1;
            m_live = id;
            m_connections[id].phase = Live;
            m_actions.toPage(id, data, size);
            while (!m_queue.empty()) {
                const int waiting = m_queue.front();
                m_queue.pop_front();
                sendBusy(waiting, now);
            }
        }
        break;
    }
    case MsgType::Bye:
        if (target >= 0) {
            m_actions.toPage(target, data, size);
            close(target, CloseNormal, now);
        }
        break;
    case MsgType::Close:
        if (target >= 0) close(target, CloseNormal, now);
        break;
    default:
        if (m_live >= 0) m_actions.toPage(m_live, data, size);
        break;
    }
}

void Sessions::tick(uint64_t now)
{
    if (m_attempt && now >= m_attemptDeadline) {
        m_attemptDeadline = now + kAttemptTimeoutMs;
        m_actions.log(LogEvent::AuthTimeout, 0, 0, 0);
        m_actions.dropLink();
    }
    for (unsigned i = 0; i < kMaxConnections; ++i) {
        Connection &c = m_connections[i];
        const int id = int(i);
        if (c.phase == Free) continue;
        if (c.phase == Closing) {
            if (now >= c.deadline) {
                c.deadline = now + kCloseTimeoutMs;
                m_actions.abort(id);
            }
            continue;
        }
        if ((c.phase == Handshake || c.phase == Waiting) && now >= c.deadline) {
            m_actions.log(LogEvent::ConnectionRefused, &c.peer, RefusedTimeout, 0);
            close(id, CloseNormal, now);
            continue;
        }
        if (!c.upgraded) continue;
        if (c.pingPending && now - c.pingPending >= kPongTimeoutMs) {
            close(id, CloseGoingAway, now);
            m_actions.abort(id);
        } else if (now - c.lastPing >= kPingIntervalMs) {
            c.lastPing = now;
            if (!c.pingPending) c.pingPending = now ? now : 1;
            m_actions.ping(id);
        }
    }
}

} // namespace net
} // namespace flyingfish
