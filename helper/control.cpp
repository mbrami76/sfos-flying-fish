// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006, REQ-FUNC-001, REQ-FUNC-002,
// REQ-FUNC-003
#include "control.h"

#include <cerrno>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "text.h"

namespace flyingfish {

namespace {

// REQ-SEC-002: the random source of the kernel.
bool kernelRandom(void *, uint8_t *out, size_t size)
{
    size_t done = 0;
#ifdef SYS_getrandom
    while (done < size) {
        const long n = syscall(SYS_getrandom, out + done, size - done, 0);
        if (n > 0) done += size_t(n);
        else if (errno != EINTR) break;
    }
    if (done == size) return true;
#endif
    const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    while (done < size) {
        const ssize_t n = ::read(fd, out + done, size - done);
        if (n > 0) done += size_t(n);
        else if (errno != EINTR) break;
    }
    ::close(fd);
    return done == size;
}

} // namespace

Control::Control(const Link::Config &link, QObject *parent)
    : QObject(parent), m_logic(*this, kernelRandom, 0), m_link(link, this), m_sampler(m_phone), m_text(0),
      m_startingCapture(false), m_captureFailure(0)
{
    // Making m_input restored a keyboard layout that an earlier run left behind.
    m_timer.setSingleShot(true);
    connect(&m_timer, SIGNAL(timeout()), this, SLOT(onTimer()));
    connect(&m_capture, SIGNAL(frameReady(quint32,int,int,QByteArray)), this,
            SLOT(onFrame(quint32,int,int,QByteArray)));
    connect(&m_capture, SIGNAL(failed(int)), this, SLOT(onCaptureFailed(int)));
    connect(&m_input, SIGNAL(failed(int)), this, SLOT(onInputFailed(int)));
}

Control::~Control()
{
    stop(control::StopShuttingDown);
}

bool Control::start()
{
    return m_logic.start();
}

void Control::stop(control::StopReason reason)
{
    m_logic.stop(reason);
    schedule();
}

bool Control::password(char out[auth::kShownChars + 1]) const
{
    m_logic.password(out);
    return m_logic.running();
}

void Control::setForceAscii(bool force)
{
    m_logic.setForceAscii(force);
}

uint64_t Control::now() const
{
    // Time asleep counts, so that no wait outlasts a suspended phone.
    timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return uint64_t(t.tv_sec) * 1000 + uint64_t(t.tv_nsec) / 1000000;
}

void Control::schedule()
{
    const uint64_t at = m_logic.deadline();
    if (!at) {
        m_timer.stop();
        return;
    }
    const uint64_t t = now();
    m_timer.start(at > t ? int(at - t) + 1 : 0);
}

void Control::onTimer()
{
    m_logic.tick(now());
    schedule();
}

size_t Control::recordLimit() { return m_logic.recordLimit(); }

void Control::linkAccepted() { m_logic.accepted(); }

void Control::linkRecord(const uint8_t *data, size_t size)
{
    m_logic.record(data, size, now());
    schedule();
}

void Control::linkBadRecord(size_t announced)
{
    m_logic.badRecord(announced);
    schedule();
}

void Control::linkLost()
{
    m_logic.disconnected();
    schedule();
}

void Control::linkRefused()
{
    log(protocol::LogEvent::ConnectionRefused, 0, 8 /* wrong or second peer on the link */, 0);
}

bool Control::listen() { return m_link.listen(); }

void Control::shutdown() { m_link.close(); }

void Control::toNet(const uint8_t *data, size_t size) { m_link.send(data, size); }

void Control::dropLink() { m_link.drop(); }

control::CaptureStart Control::startCapture(int *reason)
{
    m_startingCapture = true;
    m_captureFailure = 0;
    const bool started = m_capture.start();
    m_startingCapture = false;
    if (started) return control::CaptureStart::Started;
    *reason = m_captureFailure;
    // The display is not there yet: worth another attempt.
    return m_captureFailure == Capture::NoCompositor || m_captureFailure == Capture::ConnectionLost
        ? control::CaptureStart::NotReady : control::CaptureStart::Failed;
}

void Control::stopCapture() { m_capture.stop(); }

void Control::setScale(int percent) { m_capture.setScale(percent); }

void Control::acknowledge(uint32_t number) { m_capture.acknowledge(number); }

bool Control::openInput() { return m_input.open(m_capture.screenWidth(), m_capture.screenHeight()); }

void Control::closeInput() { m_input.close(); }

void Control::touch(int contact, int phase, int x, int y) { m_input.touch(contact, phase, x, y); }

void Control::setOrientation(int orientation) { m_input.setOrientation(orientation); }

void Control::key(int key, int action, int modifiers) { m_input.key(key, action, modifiers); }

// One text object per session: a refused paste is forgotten with it.
void Control::openText(bool forceAscii)
{
    closeText();
    m_text = new Text(&m_input, this);
    m_text->setForceAscii(forceAscii);
    connect(m_text, SIGNAL(modeChanged(int,int)), this, SLOT(onTextModeChanged(int,int)));
    connect(m_text, SIGNAL(rejected(int)), this, SLOT(onTextRejected(int)));
    connect(m_text, SIGNAL(done()), this, SLOT(onTextDone()));
    connect(m_text, SIGNAL(failed(int)), this, SLOT(onTextFailed(int)));
}

void Control::closeText()
{
    if (!m_text) return;
    Text *old = m_text;
    m_text = 0;
    old->disconnect(this);
    old->releaseAll();
    m_input.disconnect(old);
    old->deleteLater(); // the call may come from one of its own signals
}

bool Control::typeText(const uint8_t *utf8, size_t size)
{
    return m_text && m_text->type(QByteArray(reinterpret_cast<const char *>(utf8), int(size)));
}

void Control::resetText()
{
    if (m_text) m_text->resetPasteRefused();
}

void Control::setTextForceAscii(bool force)
{
    if (m_text) m_text->setForceAscii(force);
}

void Control::textMode(int *mode, int *reason)
{
    if (!m_text) return;
    *mode = m_text->mode();
    *reason = m_text->reason();
}

protocol::PhoneStatus Control::readStatus(const char *peer, bool restart)
{
    if (restart) m_sampler.reset();
    return m_sampler.sample(peer);
}

void Control::log(protocol::LogEvent event, const protocol::PeerAddress *peer, uint32_t first,
                  uint32_t second)
{
    char line[160];
    protocol::formatLogLine(event, peer, first, second, line, sizeof line);
    std::fprintf(stderr, "%s\n", line);
}

void Control::changed() { emit statusChanged(); }

void Control::onFrame(quint32 number, int width, int height, const QByteArray &jpeg)
{
    m_logic.frame(number, width, height, reinterpret_cast<const uint8_t *>(jpeg.constData()),
                  size_t(jpeg.size()));
}

void Control::onCaptureFailed(int reason)
{
    // A failed start is told by the result of start().
    if (m_startingCapture) m_captureFailure = reason;
    else m_logic.moduleFailed(control::ModuleCapture, reason);
}

void Control::onInputFailed(int reason) { m_logic.moduleFailed(control::ModuleInput, reason); }

void Control::onTextModeChanged(int, int) { m_logic.textModeChanged(); }

void Control::onTextRejected(int count) { m_logic.textRejected(count); }

void Control::onTextDone() { m_logic.textDone(); }

void Control::onTextFailed(int reason) { m_logic.moduleFailed(control::ModuleText, reason); }

} // namespace flyingfish
