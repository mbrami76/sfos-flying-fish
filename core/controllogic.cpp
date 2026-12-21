// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006, REQ-FUNC-001, REQ-FUNC-002,
// REQ-FUNC-003
#include "controllogic.h"

#include "status.h"

#include "textlogic.h"

namespace flyingfish {
namespace control {

using protocol::DecodeError;
using protocol::Direction;
using protocol::LogEvent;
using protocol::Message;
using protocol::MsgType;

Control::Control(Actions &actions, auth::Random random, void *randomContext)
    : m_actions(actions), m_random(random), m_randomContext(randomContext), m_running(false),
      m_stopReason(StopNone), m_force(false), m_state(Idle), m_authDeadline(0), m_captureRetry(0),
      m_captureAttempts(0), m_heldTexts(0), m_texts(0), m_flushing(false), m_quietMode(false), m_refusalLogged(false),
      m_refusalLoggedAt(0), m_statusOn(false), m_statusRead(false), m_statusAt(0),
      m_statusLogged(false), m_statusLoggedAt(0)
{
}

bool Control::start()
{
    if (m_running) return true;
    if (!m_password.generate(m_random, m_randomContext)) return false;
    if (!m_actions.listen()) {
        m_password.clear();
        return false;
    }
    m_limiter.reset();
    m_state = Idle;
    m_stopReason = StopNone;
    m_running = true;
    m_actions.log(LogEvent::ServerStarted, 0, 0, 0);
    m_actions.changed();
    return true;
}

void Control::stop(StopReason reason)
{
    if (!m_running) return;
    m_running = false;
    m_stopReason = reason;
    if (m_state == Live)
        end(reason == StopShuttingDown ? protocol::ByeShuttingDown : protocol::ByeStopped);
    m_state = Idle;
    m_authDeadline = 0;
    m_actions.shutdown();
    m_password.clear();
    m_limiter.reset();
    m_actions.log(LogEvent::ServerStopped, 0, uint32_t(reason), 0);
    m_actions.changed();
}

int Control::textMode() const
{
    if (m_state != Live) return m_force ? protocol::TextAscii : protocol::TextUnicode;
    int mode = protocol::TextUnicode, reason = protocol::ReasonNone;
    m_actions.textMode(&mode, &reason);
    return mode;
}

void Control::setForceAscii(bool force)
{
    if (force == m_force) return;
    m_force = force;
    if (m_state == Live) m_actions.setTextForceAscii(force);
    m_actions.changed();
}

void Control::accepted()
{
    m_state = Idle;
}

void Control::disconnected()
{
    if (m_state != Idle) clientGone();
}

size_t Control::recordLimit() const
{
    // Messages of a session that was just ended here may still be on the way.
    return protocol::maxMessageSize(Direction::NetToHelper,
                                    m_state == Live || m_state == Ending
                                        ? protocol::State::Authenticated : protocol::State::NotAuthenticated);
}

void Control::send(const Message &m)
{
    uint8_t wire[64];
    const size_t n = protocol::encode(m, wire, sizeof wire);
    if (n) m_actions.toNet(wire, n);
}

void Control::sendBye(int reason)
{
    Message m;
    m.type = MsgType::Bye;
    m.reason = uint8_t(reason);
    send(m);
}

void Control::sendClose()
{
    Message m;
    m.type = MsgType::Close;
    send(m);
}

void Control::sendTextMode()
{
    int mode = protocol::TextUnicode, reason = protocol::ReasonNone;
    m_actions.textMode(&mode, &reason);
    Message m;
    m.type = MsgType::TextMode;
    m.mode = uint8_t(mode);
    m.reason = uint8_t(reason);
    send(m);
}

void Control::sendRejected(size_t count)
{
    Message m;
    m.type = MsgType::TextRejected;
    m.count = uint16_t(count);
    send(m);
}

void Control::record(const uint8_t *data, size_t size, uint64_t now)
{
    if (!m_running || !size) return;
    if (m_state == Ending) {
        // Only the messages that begin or end a client count; the rest belongs to the ended one.
        if (data[0] != uint8_t(MsgType::ClientGone) && data[0] != uint8_t(MsgType::ClientConnected))
            return;
    }
    Message m;
    const DecodeError error = protocol::decode(
        Direction::NetToHelper, m_state == Live ? protocol::State::Authenticated : protocol::State::NotAuthenticated,
        data, size, &m);
    if (error != DecodeError::Ok) {
        protocolError(error, data[0]);
        return;
    }
    if (m.type == MsgType::ClientGone) {
        if (m_state != Idle) clientGone();
        return;
    }
    switch (m_state) {
    case Idle:
    case Ending:
        if (m.type == MsgType::ClientConnected) announce(m, now);
        else protocolError(DecodeError::WrongState, data[0]);
        break;
    case Announced:
        if (m.type == MsgType::Auth) authenticate(m, now);
        else protocolError(DecodeError::WrongState, data[0]);
        break;
    case Refused:
        protocolError(DecodeError::WrongState, data[0]);
        break;
    case Live:
        input(m, data, size, now);
        break;
    }
}

void Control::announce(const Message &m, uint64_t now)
{
    protocol::PeerAddress::parse(m.data, m.size, &m_peer);
    m_state = Announced;
    m_authDeadline = now + kAuthTimeoutMs;
    m_actions.log(LogEvent::ClientConnected, &m_peer, m.flags, 0);
}

void Control::authenticate(const Message &m, uint64_t now)
{
    m_authDeadline = 0;
    if (m.version != protocol::kProtocolVersion) {
        m_actions.log(LogEvent::AuthBadVersion, 0, m.version, 0);
        refuse(protocol::AuthBadVersion, 0);
        return;
    }
    const unsigned wait = m_limiter.waitSeconds(now);
    if (wait) {
        m_actions.log(LogEvent::AuthRateLimited, 0, wait, 0);
        refuse(protocol::AuthRateLimited, wait);
        return;
    }
    if (!m_password.matches(m.data, m.size)) {
        const bool tooMany = m_limiter.failed(now);
        m_actions.log(LogEvent::AuthWrongPassword, 0, 0, 0);
        refuse(protocol::AuthWrongPassword, 0);
        if (tooMany) stop(StopTooManyFailures);
        return;
    }
    m_limiter.reset();
    m_state = Live;
    Message ok;
    ok.type = MsgType::AuthResult;
    ok.result = protocol::AuthOk;
    send(ok);
    m_actions.log(LogEvent::AuthOk, 0, 0, 0);
    m_inputTimes.clear();
    m_captureAttempts = 0;
    m_actions.openText(m_force);
    startModules(now);
    if (m_state == Live) m_actions.changed();
}

void Control::refuse(int result, unsigned waitSeconds)
{
    Message m;
    m.type = MsgType::AuthResult;
    m.result = uint8_t(result);
    m.waitSeconds = uint16_t(waitSeconds);
    send(m);
    sendClose();
    m_state = Refused;
}

void Control::startModules(uint64_t now)
{
    m_captureRetry = 0;
    int reason = 0;
    const CaptureStart result = m_actions.startCapture(&reason);
    if (result == CaptureStart::NotReady && ++m_captureAttempts < kCaptureAttempts) {
        m_captureRetry = now + kCaptureRetryMs;
    } else if (result != CaptureStart::Started) {
        moduleFailed(ModuleCapture, reason);
        return;
    }
    // The first TEXT_MODE follows the result at once; later attempts do not repeat it.
    if (m_captureAttempts <= 1) sendTextMode();
    if (result == CaptureStart::Started && !m_actions.openInput()) moduleFailed(ModuleInput, 0);
}

void Control::input(const Message &m, const uint8_t *data, size_t size, uint64_t now)
{
    // Every message of the client counts, so that no kind of them can be used to keep this
    // process busy.
    while (!m_inputTimes.empty() && now - m_inputTimes.front() >= 1000) m_inputTimes.pop_front();
    m_inputTimes.push_back(now);
    if (m_inputTimes.size() > protocol::kMaxInputMessagesPerSecond) {
        m_actions.log(LogEvent::InputRateExceeded, 0, uint32_t(m_inputTimes.size()), 0);
        end(protocol::ByeProtocolError);
        return;
    }
    switch (m.type) {
    case MsgType::Touch:
        m_actions.touch(m.contact, m.phase, m.x, m.y);
        break;
    case MsgType::Key:
    case MsgType::Text: {
        const bool isText = m.type == MsgType::Text;
        // A key never overtakes a text, and nothing overtakes a key that waits.
        const bool wait = !m_held.empty() || (!isText && m_texts > 0);
        if (!wait) {
            if (isText) giveText(m.data, m.size);
            else m_actions.key(m.key, m.action, m.mods);
        } else if (isText && m_heldTexts >= kMaxHeldTexts) {
            size_t characters = 0;
            for (size_t i = 0; i < m.size; ++i) characters += (m.data[i] & 0xC0) != 0x80;
            sendRejected(characters);
            // At most one line a second, so that a client that keeps typing cannot fill the log.
            if (!m_refusalLogged || now - m_refusalLoggedAt >= 1000) {
                m_refusalLogged = true;
                m_refusalLoggedAt = now;
                m_actions.log(LogEvent::TextRefused, 0, uint32_t(text::Refusal::QueueFull), 0);
            }
        } else if (m_held.size() >= kMaxHeld) {
            // Dropping a key would leave another one pressed.
            protocolError(DecodeError::TooLarge, data[0]);
        } else {
            m_held.push_back(std::vector<uint8_t>(data, data + size));
            if (isText) ++m_heldTexts;
        }
        break;
    }
    case MsgType::TextReset:
        // Answered once, whether or not the mode changes.
        m_quietMode = true;
        m_actions.resetText();
        m_quietMode = false;
        if (m_state == Live) {
            sendTextMode();
            m_actions.changed();
        }
        break;
    case MsgType::Orientation:
        m_actions.setOrientation(m.mode);
        break;
    case MsgType::StatusRequest:
        status(m.mode != 0, now);
        break;
    case MsgType::FrameAck:
        m_actions.acknowledge(m.number);
        break;
    case MsgType::StreamSettings:
        m_actions.setScale(m.scale);
        break;
    default:
        protocolError(DecodeError::WrongState, data[0]);
        break;
    }
}

void Control::giveText(const uint8_t *data, size_t size)
{
    size_t characters = 0;
    for (size_t i = 0; i < size; ++i) characters += (data[i] & 0xC0) != 0x80;
    ++m_texts; // before the call: it may be done within it
    if (!m_actions.typeText(data, size) && m_state == Live) {
        --m_texts;
        sendRejected(characters);
    }
}

void Control::textDone()
{
    if (m_state != Live) return;
    if (m_texts) --m_texts;
    flushHeld();
}

void Control::flushHeld()
{
    if (m_flushing) return;
    m_flushing = true;
    while (m_state == Live && m_texts == 0 && !m_held.empty()) {
        const std::vector<uint8_t> next = m_held.front();
        m_held.pop_front();
        Message m;
        if (protocol::decode(Direction::NetToHelper, protocol::State::Authenticated, &next[0], next.size(), &m)
            != DecodeError::Ok)
            continue; // cannot happen: it passed before it was kept
        if (m.type == MsgType::Text) {
            --m_heldTexts;
            giveText(m.data, m.size);
        } else {
            m_actions.key(m.key, m.action, m.mods);
        }
    }
    m_flushing = false;
}

void Control::protocolError(DecodeError error, int type)
{
    m_actions.log(LogEvent::ProtocolError, 0, uint32_t(error), uint32_t(type));
    end(protocol::ByeProtocolError);
}

void Control::badRecord(size_t announced)
{
    m_actions.log(LogEvent::RecordRejected, 0, uint32_t(announced), 0);
    if (m_state != Idle && m_state != Ending) end(protocol::ByeProtocolError);
    m_state = Idle;
    // Nothing behind a broken record can be read.
    m_actions.dropLink();
}

void Control::end(int byeReason)
{
    const bool wasLive = m_state == Live;
    // Set first: a module that reports while it is released finds no session.
    m_state = Ending;
    sendBye(byeReason);
    sendClose();
    m_authDeadline = 0;
    if (wasLive) {
        release();
        m_actions.log(LogEvent::ClientGone, &m_peer, 0, 0);
        m_actions.changed();
    }
}

// REQ-FUNC-005, REQ-SEC-007: read only while the page asks, at most once in kIntervalMs, so
// that switching fast costs nothing.
void Control::status(bool on, uint64_t now)
{
    if (on == m_statusOn) return;
    m_statusOn = on;
    statusLog(on ? LogEvent::StatusStarted : LogEvent::StatusStopped, now);
    if (on && (!m_statusRead || now - m_statusAt >= status::kIntervalMs)) sendStatus(now, true);
}

// A line at most once a second for each change, so that a client cannot fill the log.
void Control::statusLog(LogEvent event, uint64_t now)
{
    const bool started = event == LogEvent::StatusStarted;
    if (started && m_statusLoggedAt && now - m_statusLoggedAt < 1000) return;
    if (!started && !m_statusLogged) return;
    if (started) m_statusLoggedAt = now;
    m_statusLogged = started;
    m_actions.log(event, 0, 0, 0);
}

void Control::sendStatus(uint64_t now, bool restart)
{
    m_statusRead = true;
    m_statusAt = now;
    Message m;
    m.type = MsgType::Status;
    m.status = m_actions.readStatus(m_peer.text(), restart);
    send(m);
}

void Control::release()
{
    m_captureRetry = 0;
    m_held.clear();
    m_heldTexts = 0;
    m_texts = 0;
    m_inputTimes.clear();
    if (m_statusOn) {
        m_statusOn = false;
        statusLog(LogEvent::StatusStopped, m_statusAt);
    }
    m_statusRead = false;
    m_actions.closeText();
    m_actions.closeInput();
    m_actions.stopCapture();
}

void Control::clientGone()
{
    const State was = m_state;
    m_state = Idle;
    m_authDeadline = 0;
    if (was == Live) release();
    if (was != Ending) m_actions.log(LogEvent::ClientGone, &m_peer, 0, 0);
    if (was == Live) m_actions.changed();
}

void Control::tick(uint64_t now)
{
    if (m_state == Announced && m_authDeadline && now >= m_authDeadline) {
        m_actions.log(LogEvent::AuthTimeout, 0, 0, 0);
        end(protocol::ByeProtocolError);
        return;
    }
    if (m_state == Live && m_captureRetry && now >= m_captureRetry) startModules(now);
    if (m_state == Live && m_statusOn && now >= m_statusAt + status::kIntervalMs) sendStatus(now, false);
}

uint64_t Control::deadline() const
{
    if (m_state == Announced) return m_authDeadline;
    if (m_state == Live) {
        const uint64_t next = m_statusOn ? m_statusAt + status::kIntervalMs : 0;
        return !m_captureRetry || (next && next < m_captureRetry) ? next : m_captureRetry;
    }
    return 0;
}

void Control::frame(uint32_t number, int width, int height, const uint8_t *jpeg, size_t size)
{
    if (m_state != Live) return;
    Message m;
    m.type = MsgType::Frame;
    m.number = number;
    m.width = uint16_t(width);
    m.height = uint16_t(height);
    m.data = jpeg;
    m.size = size;
    std::vector<uint8_t> wire(size + 9);
    const size_t n = protocol::encode(m, &wire[0], wire.size());
    if (n) m_actions.toNet(&wire[0], n);
}

void Control::textModeChanged()
{
    if (m_state != Live || m_quietMode) return;
    sendTextMode();
    m_actions.changed();
}

void Control::textRejected(int count)
{
    if (m_state == Live && count > 0) sendRejected(size_t(count));
}

void Control::moduleFailed(Module module, int reason)
{
    if (m_state != Live) return;
    m_actions.log(LogEvent::SessionFailed, 0, uint32_t(module), uint32_t(reason));
    end(protocol::ByeShuttingDown);
}

} // namespace control
} // namespace flyingfish
