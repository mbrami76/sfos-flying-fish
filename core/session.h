// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006: admission of connections, the queue of
// login attempts, the single session and the traffic with the privileged part. It owns no
// socket and reads no clock: the caller reports events with a time in milliseconds and carries
// out the actions.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "eventlog.h"

namespace flyingfish {
namespace net {

const unsigned kMaxConnections = 8;
const unsigned kMaxConnectionsPerPeer = 4;
const uint64_t kHandshakeTimeoutMs = 10000; // TCP accept to the end of the upgrade
const uint64_t kFirstAuthTimeoutMs = 10000; // upgrade to the first AUTH
const uint64_t kAttemptTimeoutMs = 10000;   // AUTH passed on to its result
const uint64_t kPingIntervalMs = 5000;
const uint64_t kPongTimeoutMs = 10000;
const uint64_t kCloseTimeoutMs = 5000;      // to write out the last bytes

enum RefusalReason {
    RefusedTotal = 1,
    RefusedPerPeer = 2,
    RefusedOwnAddress = 3,
    RefusedRequest = 4,
    RefusedHandshake = 5,
    RefusedTimeout = 6,
    RefusedWebSocket = 7,
    RefusedLinkPeer = 8
};

class SessionActions {
public:
    virtual ~SessionActions() {}
    // One whole protocol message for the link or for one browser.
    virtual void toHelper(const uint8_t *data, size_t size) = 0;
    virtual void toPage(int id, const uint8_t *data, size_t size) = 0;
    virtual void ping(int id) = 0;
    // Write out what is queued, then close; code 0 sends no close frame. The connection counts
    // until closed() is called, which must not happen from inside this call.
    virtual void close(int id, int code) = 0;
    // Drop the connection without waiting for it to take what is queued.
    virtual void abort(int id) = 0;
    // Close the link; the caller reports linkDown() afterwards, not from inside this call.
    virtual void dropLink() = 0;
    virtual void log(protocol::LogEvent event, const protocol::PeerAddress *peer, uint32_t first,
                     uint32_t second) = 0;
};

class Sessions {
public:
    explicit Sessions(SessionActions &actions);

    // Returns the connection id, or -1 with the refusal logged.
    int accept(const protocol::PeerAddress &peer, uint64_t now);
    void upgraded(int id, uint64_t now);
    // A binary WebSocket message from the browser.
    void message(int id, const uint8_t *data, size_t size, uint64_t now);
    void pong(int id);
    // The connection has to end with this close code (0: none).
    void end(int id, int code, uint64_t now);
    // The socket is gone; the id is free afterwards.
    void closed(int id, uint64_t now);

    void linkUp(uint64_t now);
    void linkDown(uint64_t now);
    void helperMessage(const uint8_t *data, size_t size, uint64_t now);
    void tick(uint64_t now);

    // Largest payload the browser may send now.
    size_t pageLimit(int id) const;
    unsigned count() const;
    bool linkIsUp() const { return m_link; }

private:
    enum Phase { Free, Handshake, Waiting, Queued, InFlight, Live, Closing };
    struct Connection {
        Phase phase;
        protocol::PeerAddress peer;
        uint64_t deadline;
        uint64_t lastPing;
        uint64_t pingPending; // send time of the oldest unanswered ping, 0 for none
        bool upgraded;
        std::string auth;
    };

    bool valid(int id) const;
    void startNext(uint64_t now);
    void finishAttempt(uint64_t now);
    void sendClientGone();
    void sendBye(int id, int reason);
    void sendBusy(int id, uint64_t now);
    void close(int id, int code, uint64_t now);

    SessionActions &m_actions;
    Connection m_connections[kMaxConnections];
    std::deque<int> m_queue;
    bool m_link;
    bool m_attempt;        // an AUTH is at the privileged part
    int m_attemptId;       // its connection, -1 once that connection has gone
    uint64_t m_attemptDeadline;
    int m_live;            // the authenticated connection, -1 for none
    bool m_stale;          // a session ended and its last messages may still arrive
    bool m_refusing;       // a refusal arrived; the CLOSE behind it is still to come
};

} // namespace net
} // namespace flyingfish
