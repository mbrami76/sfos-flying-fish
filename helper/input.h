// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-SEC-003, REQ-SEC-006
// Touch and key injection through two virtual devices, a multitouch screen and a keyboard. The
// devices exist only between open() and close(). No input device is read. The only right needed
// is access to /dev/uinput (group "net_bt_admin" on the phone). While the devices exist the phone's
// keyboard layout is "us"; the user's own layout comes back with close(), or at the next start
// after a crash. Nothing that is typed or touched is logged.
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QQueue>
#include <QtCore/QSocketNotifier>
#include <QtCore/QTimer>

#include "dconfsettings.h"
#include "inputstate.h"

namespace flyingfish {

class Input : public QObject {
    Q_OBJECT
public:
    // Values of the failed() signal.
    enum Failure {
        NotPermitted = 1, // /dev/uinput may not be opened: the group "net_bt_admin" is missing
        NoUinput = 2,     // there is no /dev/uinput
        SetupFailed = 3,  // a device could not be created
        BadScreen = 4,    // the screen size is not accepted
        WriteFailed = 5,  // an event could not be written
        InUse = 6         // another instance of this process has the devices
    };

    // Why text is refused; the number of the "layout-refused" log line.
    enum Refusal {
        LayoutNotSet = 1 // the phone's layout could not be changed
    };

    // Longest text of one typeAscii() call, and the most that may be waiting.
    static const int kMaxTextBytes = 4096;
    static const int kMaxQueued = 2 * kMaxTextBytes;

    explicit Input(QObject *parent = 0);
    ~Input();

    // width, height: the screen as captured, in pixels. A call while open closes first. Returns
    // false after failed() was emitted; nothing stays allocated then. The compositor needs a
    // moment to take a new device into use: ready() says when it has passed.
    bool open(int width, int height);
    // Releases everything and removes the devices. Safe at any time.
    void close();
    bool isOpen() const { return m_touchFd >= 0; }
    bool isReady() const { return m_ready; }

    // contact 0 to 10; phase, x and y as in the protocol. False when nothing was injected: not
    // ready, a value out of range, or a phase that does not fit the contact.
    bool touch(int contact, int phase, int x, int y);
    // key, action, modifiers as in the protocol. A key that follows a text is injected after it.
    // False when refused or (for an immediate key) when it does not fit the state.
    bool key(int key, int action, int modifiers);
    // REQ-FUNC-004: protocol::OrientationCode, only while the devices exist; close() undoes it.
    void setOrientation(int orientation);
    // Printable ASCII only, 1 to kMaxTextBytes bytes; anything else refuses the whole text, and so
    // does a layout that cannot be set. Typed one character at a time from the event
    // loop; textDone() follows.
    bool typeAscii(const QByteArray &text);
    // Ctrl+V, after what is already waiting; held keys are released first. pasted() or
    // pasteFailed() follows. False when not open or when the layout cannot be set.
    bool paste();
    // Lifts every contact and key and drops what is still waiting to be typed.
    void releaseAll();

    int pending() const { return m_queue.size(); }

signals:
    void ready();
    void textDone();
    // The layout was changed while text was waiting and cannot be set again: that many
    // characters are dropped. textDone() does not follow.
    void textRefused(int characters);
    // The Ctrl+V of paste() has been written.
    void pasted();
    // The layout cannot be set again: the waiting Ctrl+V is dropped.
    void pasteFailed();
    // releaseAll() ran, from a caller, from close() or before a termination signal ends the
    // process: whatever waited to be typed is gone.
    void released();
    void failed(int reason);

private slots:
    void step();
    void terminationSignal();

private:
    struct Op {
        int character; // kNamedKey, kPaste or a printable ASCII character
        int key;
        int action;
        int modifiers;
    };

    static const int kNamedKey = -1;
    static const int kPaste = -2;

    bool fail(Failure reason);
    // Sets the layout again if it was changed meanwhile.
    layout::Applied applyLayout();
    void dropText();
    bool emitTouch(const input::Events &events);
    bool emitKeys(const input::Events &events);
    bool writeEvents(int fd, const input::Events &events);
    void destroy();
    bool installSignals();
    void restoreSignals();

    int m_touchFd;
    int m_keyFd;
    bool m_ready;
    bool m_typing;
    input::TouchState m_touch;
    input::KeyState m_keys;
    DconfSettings m_layout;
    DconfOrientation m_orientation;
    QQueue<Op> m_queue;
    QTimer m_timer;
    QSocketNotifier *m_signalNotifier;
};

} // namespace flyingfish
