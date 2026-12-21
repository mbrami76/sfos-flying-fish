// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-SEC-003, REQ-SEC-006
#include "input.h"

#include <linux/input.h>
#include <linux/uinput.h>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "eventlog.h"
#include "protocol.h"

namespace flyingfish {

namespace {

// Time the compositor needs to open a new device; events sent before are lost.
const int kSettleMs = 1500;
// Time between two characters. The reader of a keyboard device has a small buffer (64 events,
// a character takes up to 8), and an overrun loses keys without a sign, releases included. This
// pause lets the reader stall for about 0.1 s; a longer stall still loses characters.
const int kCharacterMs = 16;
// Time the compositor gets to apply a changed layout before text is typed.
const int kLayoutMs = 500;
// Events that were not read are dropped when a device is removed, releases included.
const int kDrainUs = 200000;

const uint16_t kVendor = 0x1209;
const uint16_t kTouchProduct = 0x0001;
const uint16_t kKeyboardProduct = 0x0002;

const int kSignals[] = { SIGINT, SIGTERM };
struct sigaction g_previous[2];
int g_signalPipe[2] = { -1, -1 };
Input *g_owner = 0;

void onSignal(int sig)
{
    const int saved = errno;
    const char c = char(sig);
    if (::write(g_signalPipe[1], &c, 1) < 0) { /* the pipe is full: a signal is already waiting */ }
    errno = saved;
}

void logEvent(protocol::LogEvent event, uint32_t first = 0, uint32_t second = 0)
{
    char line[96];
    protocol::formatLogLine(event, 0, first, second, line, sizeof line);
    std::fprintf(stderr, "%s\n", line);
}

bool setBit(int fd, unsigned long request, int bit)
{
    return ::ioctl(fd, request, bit) >= 0;
}

bool finishDevice(int fd, uinput_user_dev *device, const char *name, uint16_t product)
{
    std::snprintf(device->name, UINPUT_MAX_NAME_SIZE, "%s", name);
    device->id.bustype = BUS_VIRTUAL;
    device->id.vendor = kVendor;
    device->id.product = product;
    device->id.version = 1;
    return ::write(fd, device, sizeof *device) == ssize_t(sizeof *device) && ::ioctl(fd, UI_DEV_CREATE) >= 0;
}

bool setupTouch(int fd, int width, int height)
{
    const int axes[] = { ABS_MT_SLOT, ABS_MT_TRACKING_ID, ABS_MT_POSITION_X, ABS_MT_POSITION_Y, ABS_X, ABS_Y };
    bool ok = setBit(fd, UI_SET_EVBIT, EV_SYN) && setBit(fd, UI_SET_EVBIT, EV_KEY)
        && setBit(fd, UI_SET_KEYBIT, BTN_TOUCH) && setBit(fd, UI_SET_EVBIT, EV_ABS)
        && setBit(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);
    for (size_t i = 0; ok && i < sizeof axes / sizeof axes[0]; ++i)
        ok = setBit(fd, UI_SET_ABSBIT, axes[i]);
    if (!ok) return false;
    uinput_user_dev device;
    std::memset(&device, 0, sizeof device);
    device.absmax[ABS_MT_SLOT] = input::kContacts - 1;
    device.absmax[ABS_MT_TRACKING_ID] = input::kMaxTrackingId;
    device.absmax[ABS_MT_POSITION_X] = device.absmax[ABS_X] = width - 1;
    device.absmax[ABS_MT_POSITION_Y] = device.absmax[ABS_Y] = height - 1;
    return finishDevice(fd, &device, "flyingfish-touch", kTouchProduct);
}

bool setupKeyboard(int fd)
{
    uint16_t keys[128];
    const size_t n = input::declaredKeys(keys, 128);
    bool ok = setBit(fd, UI_SET_EVBIT, EV_SYN) && setBit(fd, UI_SET_EVBIT, EV_KEY);
    for (size_t i = 0; ok && i < n; ++i)
        ok = setBit(fd, UI_SET_KEYBIT, keys[i]);
    if (!ok) return false;
    uinput_user_dev device;
    std::memset(&device, 0, sizeof device);
    return finishDevice(fd, &device, "flyingfish-keyboard", kKeyboardProduct);
}

} // namespace

Input::Input(QObject *parent)
    : QObject(parent), m_touchFd(-1), m_keyFd(-1), m_ready(false), m_typing(false),
      m_signalNotifier(0)
{
    // A run that did not end in close() left its layout behind.
    if (!g_owner) {
        layout::restore(m_layout);
        orientation::restore(m_orientation);
    }
    m_timer.setSingleShot(true);
    connect(&m_timer, SIGNAL(timeout()), this, SLOT(step()));
}

Input::~Input()
{
    close();
}

bool Input::fail(Failure reason)
{
    destroy();
    logEvent(reason == WriteFailed ? protocol::LogEvent::InputFailed : protocol::LogEvent::InputRefused, uint32_t(reason));
    emit failed(reason);
    return false;
}

bool Input::open(int width, int height)
{
    close();
    if (g_owner) return fail(InUse);
    if (!m_touch.configure(width, height)) return fail(BadScreen);

    // Two descriptors: one device each. A refusal is reported once, without retry.
    int *fds[] = { &m_touchFd, &m_keyFd };
    for (int i = 0; i < 2; ++i) {
        *fds[i] = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (*fds[i] < 0)
            return fail(errno == EACCES || errno == EPERM ? NotPermitted
                        : errno == ENOENT || errno == ENODEV ? NoUinput : SetupFailed);
    }
    // Before the devices exist, so that a signal never finds them without a handler.
    if (!installSignals()) return fail(SetupFailed);
    if (!setupTouch(m_touchFd, width, height) || !setupKeyboard(m_keyFd)) return fail(SetupFailed);
    m_keys = input::KeyState();
    // Within the settle time the compositor also takes the new layout.
    applyLayout();
    logEvent(protocol::LogEvent::InputStarted, uint32_t(width), uint32_t(height));
    m_timer.start(kSettleMs);
    return true;
}

void Input::close()
{
    if (!isOpen() && m_keyFd < 0) return;
    releaseAll();
    if (!isOpen()) return; // the release failed and has already closed
    destroy();
    logEvent(protocol::LogEvent::InputStopped);
}

void Input::destroy()
{
    // A compositor that loses a touch screen while it is still opening it can crash, so a
    // close within the settle time waits for its end.
    if (!m_ready && m_timer.isActive() && m_timer.remainingTime() > 0)
        ::usleep(useconds_t(m_timer.remainingTime()) * 1000);
    m_timer.stop();
    m_queue.clear();
    m_typing = false;
    m_ready = false;
    int *fds[] = { &m_touchFd, &m_keyFd };
    for (int i = 0; i < 2; ++i) {
        if (*fds[i] < 0) continue;
        ::ioctl(*fds[i], UI_DEV_DESTROY); // fails harmlessly for a device that was not created
        ::close(*fds[i]);
        *fds[i] = -1;
    }
    // Only the instance that has the devices set the layout and the orientation.
    if (g_owner == this) {
        layout::restore(m_layout);
        orientation::restore(m_orientation);
    }
    restoreSignals();
}

void Input::setOrientation(int orientation)
{
    if (g_owner != this) return;
    if (orientation == protocol::OrientationOwn) orientation::restore(m_orientation);
    else orientation::apply(m_orientation, orientation == protocol::OrientationLandscape ? "landscape" : "portrait");
}

bool Input::installSignals()
{
    if (::pipe2(g_signalPipe, O_NONBLOCK | O_CLOEXEC) < 0) return false;
    g_owner = this;
    m_signalNotifier = new QSocketNotifier(g_signalPipe[0], QSocketNotifier::Read, this);
    connect(m_signalNotifier, SIGNAL(activated(int)), this, SLOT(terminationSignal()));
    struct sigaction action;
    std::memset(&action, 0, sizeof action);
    action.sa_handler = onSignal;
    action.sa_flags = SA_RESTART;
    sigemptyset(&action.sa_mask);
    for (int i = 0; i < 2; ++i) sigaction(kSignals[i], &action, &g_previous[i]);
    return true;
}

void Input::restoreSignals()
{
    if (g_owner != this) return;
    for (int i = 0; i < 2; ++i) sigaction(kSignals[i], &g_previous[i], 0);
    // REQ-SEC-004: a signal may have arrived and not been handled yet, when the session ends for
    // another reason at the same time (a stop of the units takes the link down first). It is raised
    // again below; dropped, the process would stay until it is killed.
    char pending = 0;
    const bool signalled = ::read(g_signalPipe[0], &pending, 1) == 1;
    // May be called from the notifier's own signal.
    m_signalNotifier->setEnabled(false);
    m_signalNotifier->deleteLater();
    m_signalNotifier = 0;
    for (int i = 0; i < 2; ++i) {
        ::close(g_signalPipe[i]);
        g_signalPipe[i] = -1;
    }
    g_owner = 0;
    if (signalled) std::raise(pending);
}

// Releases everything, then lets the signal act as it would have done without open().
void Input::terminationSignal()
{
    char c = 0;
    if (::read(g_signalPipe[0], &c, 1) != 1) return;
    // close() puts back what was in place before open(); the signal goes there.
    close();
    std::raise(c);
}

bool Input::writeEvents(int fd, const input::Events &events)
{
    for (size_t i = 0; i < events.count; ++i) {
        input_event e;
        std::memset(&e, 0, sizeof e);
        e.type = events.item[i].type;
        e.code = events.item[i].code;
        e.value = events.item[i].value;
        if (::write(fd, &e, sizeof e) != ssize_t(sizeof e)) return false;
    }
    return true;
}

bool Input::emitTouch(const input::Events &events)
{
    return writeEvents(m_touchFd, events) || fail(WriteFailed);
}

bool Input::emitKeys(const input::Events &events)
{
    return writeEvents(m_keyFd, events) || fail(WriteFailed);
}

bool Input::touch(int contact, int phase, int x, int y)
{
    if (!m_ready) return false;
    input::Events events;
    if (m_touch.apply(contact, phase, x, y, &events) != input::Result::Ok) return false;
    return emitTouch(events);
}

bool Input::key(int key, int action, int modifiers)
{
    if (!isOpen()) return false;
    if (m_queue.isEmpty() && m_ready) {
        input::Events events;
        if (m_keys.key(key, action, modifiers, &events) != input::Result::Ok) return false;
        return emitKeys(events);
    }
    // Waits behind the text: check the values now, the state when its turn comes.
    input::KeyState probe;
    input::Events unused;
    const input::Result check = probe.key(key, action, modifiers, &unused);
    if (check == input::Result::OutOfRange || check == input::Result::Refused || m_queue.size() >= kMaxQueued)
        return false;
    const Op op = { kNamedKey, key, action, modifiers };
    m_queue.enqueue(op);
    return true;
}

bool Input::typeAscii(const QByteArray &text)
{
    if (!isOpen() || text.isEmpty() || text.size() > kMaxTextBytes || m_queue.size() + text.size() > kMaxQueued)
        return false;
    for (int i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text.at(i));
        if (c < 0x20 || c > 0x7E) return false;
    }
    // REQ-FUNC-002: the whole text or nothing.
    const layout::Applied applied = applyLayout();
    if (applied == layout::Applied::Failed) return false;
    const bool changed = applied == layout::Applied::Changed;
    for (int i = 0; i < text.size(); ++i) {
        const Op op = { static_cast<unsigned char>(text.at(i)), 0, 0, 0 };
        m_queue.enqueue(op);
    }
    m_typing = true;
    if (m_ready && (changed || !m_timer.isActive())) m_timer.start(changed ? kLayoutMs : 0);
    return true;
}

bool Input::paste()
{
    if (!isOpen() || m_queue.size() >= kMaxQueued) return false;
    const layout::Applied applied = applyLayout();
    if (applied == layout::Applied::Failed) return false;
    const bool changed = applied == layout::Applied::Changed;
    const Op op = { kPaste, 0, 0, 0 };
    m_queue.enqueue(op);
    if (m_ready && (changed || !m_timer.isActive())) m_timer.start(changed ? kLayoutMs : 0);
    return true;
}

layout::Applied Input::applyLayout()
{
    const layout::Applied applied = layout::apply(m_layout);
    if (applied == layout::Applied::Failed)
        logEvent(protocol::LogEvent::LayoutRefused, uint32_t(LayoutNotSet));
    return applied;
}

// Removes the waiting characters; named keys stay.
void Input::dropText()
{
    int dropped = 0;
    for (int i = m_queue.size() - 1; i >= 0; --i) {
        if (m_queue.at(i).character < 0) continue;
        m_queue.removeAt(i);
        ++dropped;
    }
    m_typing = false;
    emit textRefused(dropped);
}

// First call after open(): the devices are ready. Then one queued operation per call; keys that
// follow a text go together with no pause.
void Input::step()
{
    if (!m_ready) {
        m_ready = true;
        emit ready();
    }
    bool typed = false;
    while (isOpen() && !m_queue.isEmpty()) {
        const Op op = m_queue.head();
        if (op.character != kNamedKey) {
            if (typed) break;
            // Someone changed the layout during the text: set it again before going on.
            const layout::Applied applied = applyLayout();
            if (applied == layout::Applied::Changed) {
                m_timer.start(kLayoutMs);
                return;
            }
            if (applied == layout::Applied::Failed) {
                if (op.character == kPaste) {
                    m_queue.dequeue();
                    emit pasteFailed();
                } else {
                    dropText();
                }
                continue;
            }
        }
        m_queue.dequeue();
        input::Events events;
        if (op.character >= 0) {
            m_keys.character(op.character, &events);
            typed = true;
        } else if (op.character == kPaste) {
            m_keys.paste(&events);
            typed = true;
        } else {
            m_keys.key(op.key, op.action, op.modifiers, &events);
        }
        if (!emitKeys(events)) return;
        if (op.character == kPaste) emit pasted();
    }
    // The pause also follows the last character, so that a new text does not run into it.
    if (typed) m_timer.start(kCharacterMs);
    else if (isOpen() && m_typing) {
        m_typing = false;
        emit textDone();
    }
}

void Input::releaseAll()
{
    m_queue.clear();
    m_typing = false;
    // The timer also ends the settle time after open(): leave that one running.
    if (m_ready) m_timer.stop();
    emit released();
    if (!isOpen() || m_keyFd < 0) return;
    const bool held = m_touch.anyActive() || m_keys.anyHeld();
    input::Events touches;
    m_touch.releaseAll(&touches);
    input::Events keys;
    m_keys.releaseAll(&keys);
    if (!emitTouch(touches) || !emitKeys(keys)) return;
    if (held) ::usleep(kDrainUs);
}

} // namespace flyingfish
