// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001, REQ-COMP-003, REQ-SEC-003, REQ-SEC-006
// Screen capture through the compositor's recorder protocol. The module is active only between
// start() and stop(); in between it delivers JPEG frames, only when the screen changed, with one
// frame in flight. It opens no file and no network socket.
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QSocketNotifier>

#include "pacing.h"
#include "screen.h"

struct wl_buffer;
struct wl_display;
struct wl_output;
struct wl_registry;
struct wl_shm;
struct lipstick_recorder;
struct lipstick_recorder_manager;

namespace flyingfish {

class Capture : public QObject {
    Q_OBJECT
public:
    // Values of the failed() signal.
    enum Failure {
        NoCompositor = 1,    // no display socket, or it does not answer
        NotPermitted = 2,    // the compositor refuses the recorder: the group "privileged" is missing
        ProtocolError = 3,   // the compositor closed the connection with an error
        BadSetup = 4,        // size, stride or format outside what is accepted
        OutOfMemory = 5,     // buffers could not be created
        EncodeFailed = 6,    // a frame does not fit the limit even at the lowest quality
        CompositorFailed = 7,// the compositor could not record a frame
        ConnectionLost = 8,  // the connection ended
        BadTransform = 9     // the compositor announced a transform that is not known
    };

    explicit Capture(QObject *parent = 0);
    ~Capture();

    // Connects, checks the setup and asks for the first frame. A call while active starts over
    // for a new client (nothing in flight, frame at once). Returns false after failed() was
    // emitted; nothing stays allocated then.
    bool start();
    // Releases the connection and the buffers. Safe at any time, also when not started.
    void stop();
    bool isActive() const { return m_active; }
    // The screen as captured, in pixels; meaningful while active.
    int screenWidth() const { return m_geometry.width; }
    int screenHeight() const { return m_geometry.height; }

    // 100 or 50; anything else is refused. A change produces a frame at once. The value returns to
    // 100 at stop().
    bool setScale(int percent);
    // The client received frame number. Wrong or repeated numbers are ignored.
    void acknowledge(quint32 number);

    // Lowers the longest JPEG that is sent (never raises it above what the protocol allows).
    void setMaxJpegBytes(int bytes);

signals:
    // width and height are those of the JPEG.
    void frameReady(quint32 number, int width, int height, const QByteArray &jpeg);
    // reason is a Failure value. After it the module is stopped.
    void failed(int reason);

private slots:
    void onReadable();
    void pump();

private:
    friend struct CaptureCallbacks;

    struct Buffer {
        wl_buffer *wl;
        uchar *data;
        size_t size;
    };

    bool connectCompositor();
    bool allocateBuffers();
    void releaseBuffers();
    bool createBuffer(Buffer *b);
    void teardown();
    void fail(Failure reason);
    void checkConnection();
    void schedulePump();
    void arm();
    void handleFrame(int index);
    bool sendFrame(int index, quint64 hash);
    bool encode(int index, QByteArray *jpeg, int *width, int *height);
    quint64 hashBuffer(int index) const;
    void flush();

    // callbacks of the compositor; they only record what happened and queue pump()
    void onGlobal(wl_registry *registry, quint32 name, const char *interface, quint32 version);
    void onSetup(int width, int height, int stride, int format);
    void onFrame(wl_buffer *buffer, int transform);
    void onFailed();

    bool m_active;
    pacing::FramePacer m_pacer;
    int m_maxJpegBytes;

    wl_display *m_display;
    wl_registry *m_registry;
    wl_shm *m_shm;
    wl_output *m_output;
    lipstick_recorder_manager *m_manager;
    lipstick_recorder *m_recorder;
    QSocketNotifier *m_notifier;

    bool m_setupSeen;
    int m_setupWidth, m_setupHeight, m_setupStride, m_setupFormat;
    screen::ScreenGeometry m_geometry;
    Buffer m_buffers[2];
    int m_armed;       // buffer the compositor may be writing, or -1
    int m_held;        // buffer with the newest unsent content, or -1
    quint64 m_heldHash;
    bool m_haveSent;
    quint64 m_sentHash;

    int m_frameBuffer; // buffer reported by the last frame event, or -1
    int m_transform;     // transform of the frame event just received
    int m_heldTransform;
    bool m_setupDirty;
    bool m_compositorFailed;
    bool m_pumpQueued;
};

} // namespace flyingfish
