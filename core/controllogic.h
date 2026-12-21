// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006, REQ-FUNC-001, REQ-FUNC-002,
// REQ-FUNC-003: what the privileged part does with the server's start and stop, with the records
// of the link and with what its modules report. It owns no socket and no device and reads no
// clock: the caller reports events with a time in milliseconds and carries out the actions.
// Everything that comes over the link is treated as hostile.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "auth.h"
#include "eventlog.h"
#include "protocol.h"

namespace flyingfish {
namespace control {

const uint64_t kAuthTimeoutMs = uint64_t(protocol::kAuthTimeoutSeconds) * 1000;
const uint64_t kCaptureRetryMs = 1000;
const unsigned kCaptureAttempts = 5;
const size_t kMaxHeld = 4096;    // messages waiting behind a text
const size_t kMaxHeldTexts = 8;  // of which texts

enum StopReason { StopNone = 0, StopRequested = 1, StopTooManyFailures = 2, StopShuttingDown = 3, StopOwnerGone = 4 };
enum Module { ModuleCapture = 1, ModuleInput = 2, ModuleText = 3 };
enum class CaptureStart { Started, NotReady, Failed };

class Actions {
public:
    virtual ~Actions() {}

    // Link. listen() is false when the socket cannot be made; shutdown() writes out what is
    // queued and closes the connection and the socket.
    virtual bool listen() = 0;
    virtual void shutdown() = 0;
    virtual void toNet(const uint8_t *data, size_t size) = 0;
    // Writes out and ends the connection; disconnected() may follow, not from inside this call.
    virtual void dropLink() = 0;

    // Modules. A module may report a failure from inside any of these calls, except
    // startCapture(), whose result says it.
    virtual CaptureStart startCapture(int *reason) = 0;
    virtual void stopCapture() = 0;
    virtual void setScale(int percent) = 0;
    virtual void acknowledge(uint32_t number) = 0;
    virtual bool openInput() = 0;
    virtual void closeInput() = 0; // releases every contact and key
    virtual void touch(int contact, int phase, int x, int y) = 0;
    // protocol::OrientationCode. closeInput() puts the phone's own setting back.
    virtual void setOrientation(int orientation) = 0;
    virtual void key(int key, int action, int modifiers) = 0;
    virtual void openText(bool forceAscii) = 0;
    virtual void closeText() = 0;  // drops waiting texts and empties the clipboard
    // False when the whole text is refused; otherwise textDone() follows, maybe from inside.
    virtual bool typeText(const uint8_t *utf8, size_t size) = 0;
    virtual void resetText() = 0;
    virtual void setTextForceAscii(bool force) = 0;
    virtual void textMode(int *mode, int *reason) = 0;
    // REQ-FUNC-005: one reading of the phone; restart forgets the earlier ones.
    virtual protocol::PhoneStatus readStatus(const char *peer, bool restart) = 0;

    virtual void log(protocol::LogEvent event, const protocol::PeerAddress *peer, uint32_t first,
                     uint32_t second) = 0;
    virtual void changed() = 0;
};

class Control {
public:
    Control(Actions &actions, auth::Random random, void *randomContext);

    // A new password, then listening. True when the server runs.
    bool start();
    void stop(StopReason reason);

    bool running() const { return m_running; }
    StopReason stopReason() const { return m_stopReason; }
    void password(char out[auth::kShownChars + 1]) const { m_password.shown(out); }
    bool connected() const { return m_state == Live; }
    const char *peer() const { return connected() ? m_peer.text() : ""; }
    int textMode() const; // protocol::TextModeCode
    bool forceAscii() const { return m_force; }
    void setForceAscii(bool force);

    // The connection from the network part, already checked, and its end.
    void accepted();
    void disconnected();
    // Largest record to accept now.
    size_t recordLimit() const;
    void record(const uint8_t *data, size_t size, uint64_t now);
    void badRecord(size_t announced);

    void tick(uint64_t now);
    // When tick() is wanted next; 0 for never.
    uint64_t deadline() const;

    // From the modules.
    void frame(uint32_t number, int width, int height, const uint8_t *jpeg, size_t size);
    void textModeChanged();
    void textRejected(int count);
    void textDone();
    void moduleFailed(Module module, int reason);

private:
    // Idle: no client. Announced: connected, no AUTH yet. Refused: told so, waiting to hear it
    // is gone. Live: authenticated. Ending: ended here; what was on the way is thrown away.
    enum State { Idle, Announced, Refused, Live, Ending };

    void take(const protocol::Message &m, uint64_t now);
    void announce(const protocol::Message &m, uint64_t now);
    void authenticate(const protocol::Message &m, uint64_t now);
    void refuse(int result, unsigned waitSeconds);
    void input(const protocol::Message &m, const uint8_t *data, size_t size, uint64_t now);
    void giveText(const uint8_t *data, size_t size);
    void flushHeld();
    void startModules(uint64_t now);
    void protocolError(protocol::DecodeError error, int type);
    // BYE, CLOSE and release.
    void end(int byeReason);
    void release();
    void clientGone();
    void send(const protocol::Message &m);
    void sendBye(int reason);
    void sendClose();
    void sendTextMode();
    void sendRejected(size_t count);
    void status(bool on, uint64_t now);
    void sendStatus(uint64_t now, bool restart);
    void statusLog(protocol::LogEvent event, uint64_t now);

    Actions &m_actions;
    auth::Random m_random;
    void *m_randomContext;
    bool m_running;
    StopReason m_stopReason;
    auth::Password m_password;
    auth::RateLimiter m_limiter;
    bool m_force;

    State m_state;
    protocol::PeerAddress m_peer;
    uint64_t m_authDeadline;
    uint64_t m_captureRetry;
    unsigned m_captureAttempts;
    std::deque<uint64_t> m_inputTimes;
    std::deque<std::vector<uint8_t> > m_held; // KEY and TEXT messages behind a text
    size_t m_heldTexts;
    unsigned m_texts;   // accepted by the text module and not done
    bool m_flushing;
    bool m_quietMode;
    bool m_refusalLogged;
    uint64_t m_refusalLoggedAt;
    bool m_statusOn;
    bool m_statusRead;       // whether a reading was made in this session
    uint64_t m_statusAt;     // of the last reading
    bool m_statusLogged;
    uint64_t m_statusLoggedAt;
};

} // namespace control
} // namespace flyingfish
