// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami
//
// The use of the compositor's recorder protocol (registry binding, setup and frame events,
// shared-memory buffers, upside-down frames) follows Lipstick2vnc:
// Copyright (C) 2014 Jolla Ltd., licensed under the GNU General Public License, version 2 or
// (at your option) any later version.

// REQ-FUNC-001, REQ-COMP-003, REQ-SEC-003, REQ-SEC-006
#include "capture.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QMetaObject>
#include <QtGui/QImage>

#include <wayland-client.h>

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "eventlog.h"
#include "jpegencode.h"
#include "protocol_limits.h"
#include "wayland-lipstick-recorder-client-protocol.h"

#ifndef SYS_memfd_create
#if defined(__i386__)
#define SYS_memfd_create 356
#elif defined(__aarch64__)
#define SYS_memfd_create 279
#elif defined(__arm__)
#define SYS_memfd_create 385
#elif defined(__x86_64__)
#define SYS_memfd_create 319
#endif
#endif

namespace flyingfish {

namespace {

// Type byte, frame number, width and height of the frame message.
const int kFrameHeaderBytes = 9;
const int kStartQuality = 80;
// Socket of the compositor, used only when the environment does not name one.
const char kDefaultSocket[] = "/run/display/wayland-0";

void logEvent(protocol::LogEvent e, uint32_t a = 0, uint32_t b = 0)
{
    char line[96];
    protocol::formatLogLine(e, 0, a, b, line, sizeof line);
    std::fprintf(stderr, "%s\n", line);
}

// REQ-SEC-006: the screen content stays in memory. An anonymous memory file is preferred; the
// fallback is a file in the private runtime directory of the user, removed at once.
int createSharedMemory(size_t size)
{
    int fd = -1;
#ifdef SYS_memfd_create
    fd = int(syscall(SYS_memfd_create, "flyingfish-capture", 1u /* MFD_CLOEXEC */));
#endif
    if (fd < 0) {
        const char *dir = std::getenv("XDG_RUNTIME_DIR");
        if (!dir || !*dir) return -1;
        char path[256];
        if (std::snprintf(path, sizeof path, "%s/flyingfish-capture-XXXXXX", dir) >= int(sizeof path)) return -1;
        fd = mkostemp(path, O_CLOEXEC);
        if (fd < 0) return -1;
        fchmod(fd, 0600);
        unlink(path);
    }
    if (ftruncate(fd, off_t(size)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

} // namespace

// Static entry points of the compositor's events.
struct CaptureCallbacks {
    static void global(void *d, wl_registry *r, uint32_t name, const char *iface, uint32_t version)
    {
        static_cast<Capture *>(d)->onGlobal(r, name, iface, version);
    }
    static void globalRemove(void *, wl_registry *, uint32_t) {}
    static void setup(void *d, lipstick_recorder *, int w, int h, int stride, int format)
    {
        static_cast<Capture *>(d)->onSetup(w, h, stride, format);
    }
    static void frame(void *d, lipstick_recorder *, wl_buffer *b, uint32_t, int transform)
    {
        static_cast<Capture *>(d)->onFrame(b, transform);
    }
    static void failed(void *d, lipstick_recorder *, int, wl_buffer *)
    {
        static_cast<Capture *>(d)->onFailed();
    }
    static void cancelled(void *, lipstick_recorder *, wl_buffer *) {}
};

Capture::Capture(QObject *parent)
    : QObject(parent), m_active(false), m_maxJpegBytes(int(protocol::kMaxHelperToPageMessage) - kFrameHeaderBytes),
      m_display(0), m_registry(0), m_shm(0), m_output(0), m_manager(0), m_recorder(0), m_notifier(0),
      m_setupSeen(false), m_setupWidth(0), m_setupHeight(0), m_setupStride(0), m_setupFormat(0),
      m_armed(-1), m_held(-1), m_heldHash(0), m_haveSent(false), m_sentHash(0), m_frameBuffer(-1),
      m_transform(0), m_heldTransform(0), m_setupDirty(false), m_compositorFailed(false), m_pumpQueued(false)
{
    for (int i = 0; i < 2; ++i) {
        m_buffers[i].wl = 0;
        m_buffers[i].data = 0;
        m_buffers[i].size = 0;
    }
}

Capture::~Capture()
{
    teardown();
}

void Capture::setMaxJpegBytes(int bytes)
{
    const int limit = int(protocol::kMaxHelperToPageMessage) - kFrameHeaderBytes;
    if (bytes > 0 && bytes <= limit) m_maxJpegBytes = bytes;
}

bool Capture::setScale(int percent)
{
    if (percent < 0 || !m_pacer.setScale(unsigned(percent))) return false;
    if (m_active) arm();
    return true;
}

bool Capture::start()
{
    if (m_active) {
        // A new client: nothing of the old one is in flight, and a frame is wanted at once.
        m_pacer.start();
        m_held = -1;
        arm();
        return true;
    }
    m_setupSeen = false;
    m_setupDirty = false;
    m_compositorFailed = false;
    m_frameBuffer = -1;
    m_armed = -1;
    m_held = -1;
    m_haveSent = false;
    if (!connectCompositor()) return false;
    const screen::SetupCheck check = screen::checkSetup(m_setupWidth, m_setupHeight, m_setupStride, m_setupFormat, &m_geometry);
    if (check != screen::SetupCheck::Ok) { fail(BadSetup); return false; }
    if (!allocateBuffers()) { fail(OutOfMemory); return false; }
    m_active = true;
    m_pacer.start();
    m_notifier = new QSocketNotifier(wl_display_get_fd(m_display), QSocketNotifier::Read, this);
    connect(m_notifier, SIGNAL(activated(int)), this, SLOT(onReadable()));
    logEvent(protocol::LogEvent::CaptureStarted, uint32_t(m_geometry.width), uint32_t(m_geometry.height));
    arm();
    return m_active;
}

void Capture::stop()
{
    const bool wasActive = m_active;
    m_active = false;
    teardown();
    m_pacer.stop();
    if (wasActive) logEvent(protocol::LogEvent::CaptureStopped);
}

void Capture::fail(Failure reason)
{
    m_active = false;
    teardown();
    m_pacer.stop();
    logEvent(reason == NotPermitted ? protocol::LogEvent::CaptureRefused : protocol::LogEvent::CaptureFailed, uint32_t(reason));
    emit failed(int(reason));
}

void Capture::teardown()
{
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = 0;
    }
    releaseBuffers();
    if (m_recorder) { lipstick_recorder_destroy(m_recorder); m_recorder = 0; }
    if (m_manager) { lipstick_recorder_manager_destroy(m_manager); m_manager = 0; }
    if (m_output) { wl_output_destroy(m_output); m_output = 0; }
    if (m_shm) { wl_shm_destroy(m_shm); m_shm = 0; }
    if (m_registry) { wl_registry_destroy(m_registry); m_registry = 0; }
    if (m_display) {
        wl_display_flush(m_display);
        wl_display_disconnect(m_display);
        m_display = 0;
    }
    m_armed = -1;
    m_held = -1;
    m_frameBuffer = -1;
    m_haveSent = false;
}

bool Capture::connectCompositor()
{
    m_display = wl_display_connect(std::getenv("WAYLAND_DISPLAY") ? 0 : kDefaultSocket);
    if (!m_display) { fail(NoCompositor); return false; }
    static const wl_registry_listener registryListener = {CaptureCallbacks::global, CaptureCallbacks::globalRemove};
    m_registry = wl_display_get_registry(m_display);
    wl_registry_add_listener(m_registry, &registryListener, this);
    if (wl_display_roundtrip(m_display) < 0) { fail(NoCompositor); return false; }
    // A compositor that does not offer the recorder to this client, or that closes the
    // connection when it is bound, means the group "privileged" is missing.
    if (!m_manager) { fail(NotPermitted); return false; }
    if (!m_shm || !m_output) { fail(ProtocolError); return false; }
    static const lipstick_recorder_listener recorderListener = {
        CaptureCallbacks::setup, CaptureCallbacks::frame, CaptureCallbacks::failed, CaptureCallbacks::cancelled};
    m_recorder = lipstick_recorder_manager_create_recorder(m_manager, m_output);
    lipstick_recorder_add_listener(m_recorder, &recorderListener, this);
    if (wl_display_roundtrip(m_display) < 0) {
        fail(wl_display_get_error(m_display) == EPROTO ? NotPermitted : ConnectionLost);
        return false;
    }
    if (!m_setupSeen && wl_display_roundtrip(m_display) < 0) { fail(ConnectionLost); return false; }
    if (!m_setupSeen) { fail(BadSetup); return false; }
    return true;
}

void Capture::onGlobal(wl_registry *registry, quint32 name, const char *interface, quint32 version)
{
    if (!std::strcmp(interface, "lipstick_recorder_manager") && !m_manager) {
        m_manager = static_cast<lipstick_recorder_manager *>(
            wl_registry_bind(registry, name, &lipstick_recorder_manager_interface, 1));
    } else if (!std::strcmp(interface, "wl_shm") && !m_shm) {
        m_shm = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (!std::strcmp(interface, "wl_output") && !m_output) {
        m_output = static_cast<wl_output *>(wl_registry_bind(registry, name, &wl_output_interface, 1));
    }
    (void)version;
}

void Capture::onSetup(int width, int height, int stride, int format)
{
    m_setupSeen = true;
    m_setupWidth = width;
    m_setupHeight = height;
    m_setupStride = stride;
    m_setupFormat = format;
    if (m_active) {
        m_setupDirty = true;
        schedulePump();
    }
}

void Capture::onFrame(wl_buffer *buffer, int transform)
{
    for (int i = 0; i < 2; ++i) {
        if (m_buffers[i].wl && m_buffers[i].wl == buffer) {
            m_frameBuffer = i;
            m_transform = transform;
            schedulePump();
            return;
        }
    }
}

void Capture::onFailed()
{
    m_compositorFailed = true;
    schedulePump();
}

void Capture::schedulePump()
{
    // Work happens outside the compositor's event dispatch, so that a slot may call stop().
    if (m_pumpQueued) return;
    m_pumpQueued = true;
    QMetaObject::invokeMethod(this, "pump", Qt::QueuedConnection);
}

void Capture::onReadable()
{
    if (!m_display) return;
    while (wl_display_prepare_read(m_display) != 0)
        wl_display_dispatch_pending(m_display);
    if (wl_display_read_events(m_display) < 0) { fail(ConnectionLost); return; }
    if (wl_display_dispatch_pending(m_display) < 0) { checkConnection(); return; }
    flush();
}

void Capture::checkConnection()
{
    fail(wl_display_get_error(m_display) == EPROTO ? ProtocolError : ConnectionLost);
}

void Capture::flush()
{
    if (m_display && wl_display_flush(m_display) < 0 && errno != EAGAIN) fail(ConnectionLost);
}

bool Capture::createBuffer(Buffer *b)
{
    const size_t size = m_geometry.bytes;
    const int fd = createSharedMemory(size);
    if (fd < 0) return false;
    void *p = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { close(fd); return false; }
    wl_shm_pool *pool = wl_shm_create_pool(m_shm, fd, int(size));
    // The compositor takes the layout from the setup event; the buffer format only has to be one
    // that wl_shm knows.
    b->wl = wl_shm_pool_create_buffer(pool, 0, m_geometry.width, m_geometry.height, m_geometry.stride,
                                      WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    b->data = static_cast<uchar *>(p);
    b->size = size;
    return true;
}

bool Capture::allocateBuffers()
{
    for (int i = 0; i < 2; ++i) {
        if (!createBuffer(&m_buffers[i])) { releaseBuffers(); return false; }
    }
    return true;
}

void Capture::releaseBuffers()
{
    for (int i = 0; i < 2; ++i) {
        if (m_buffers[i].wl) wl_buffer_destroy(m_buffers[i].wl);
        if (m_buffers[i].data) munmap(m_buffers[i].data, m_buffers[i].size);
        m_buffers[i].wl = 0;
        m_buffers[i].data = 0;
        m_buffers[i].size = 0;
    }
}

// Asks for the next frame, always into the buffer that is not held, so that the newest unsent
// content is never overwritten while it waits.
void Capture::arm()
{
    if (!m_active || !m_recorder) return;
    if (m_armed < 0) {
        for (int i = 0; i < 2; ++i) {
            if (i != m_held && m_buffers[i].wl) {
                lipstick_recorder_record_frame(m_recorder, m_buffers[i].wl);
                m_armed = i;
                break;
            }
        }
    }
    // A repaint only has an effect while a frame is requested.
    if (m_armed >= 0 && m_pacer.takeRepaint()) lipstick_recorder_repaint(m_recorder);
    flush();
}

void Capture::pump()
{
    m_pumpQueued = false;
    if (!m_active) return;
    if (m_setupDirty) {
        m_setupDirty = false;
        m_frameBuffer = -1;
        m_armed = -1; // a new setup cancels pending requests
        screen::ScreenGeometry g;
        if (screen::checkSetup(m_setupWidth, m_setupHeight, m_setupStride, m_setupFormat, &g) != screen::SetupCheck::Ok) {
            fail(BadSetup);
            return;
        }
        if (g.width != m_geometry.width || g.height != m_geometry.height || g.stride != m_geometry.stride ||
            g.layout != m_geometry.layout) {
            releaseBuffers();
            m_geometry = g;
            m_held = -1;
            m_haveSent = false;
            if (!allocateBuffers()) { fail(OutOfMemory); return; }
            m_pacer.wantFrame();
        }
    } else if (m_compositorFailed) {
        fail(CompositorFailed);
        return;
    } else if (m_frameBuffer >= 0) {
        const int b = m_frameBuffer;
        m_frameBuffer = -1;
        m_armed = -1;
        handleFrame(b);
        if (!m_active) return;
    }
    arm();
}

quint64 Capture::hashBuffer(int index) const
{
    // Not a security hash: it only has to tell a changed screen from an unchanged one.
    const uchar *p = m_buffers[index].data;
    const size_t n = m_buffers[index].size;
    quint64 h = 1469598103934665603ULL;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        quint64 w;
        std::memcpy(&w, p + i, 8);
        h ^= w;
        h *= 1099511628211ULL;
        h ^= h >> 29;
    }
    for (; i < n; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}

void Capture::handleFrame(int index)
{
    if (m_transform != LIPSTICK_RECORDER_TRANSFORM_NORMAL && m_transform != LIPSTICK_RECORDER_TRANSFORM_Y_INVERTED) {
        fail(BadTransform);
        return;
    }
    const quint64 hash = hashBuffer(index);
    const bool changed = !m_haveSent || hash != m_sentHash;
    switch (m_pacer.onScreenFrame(changed)) {
    case pacing::FrameDecision::Skip:
        m_held = -1;
        break;
    case pacing::FrameDecision::Encode:
        m_held = index;
        m_heldTransform = m_transform;
        sendFrame(index, hash);
        break;
    case pacing::FrameDecision::Hold:
        m_held = index;
        m_heldHash = hash;
        m_heldTransform = m_transform;
        break;
    }
}

bool Capture::encode(int index, QByteArray *jpeg, int *width, int *height)
{
    QImage::Format format = QImage::Format_RGBA8888;
    if (m_geometry.layout == screen::PixelLayout::Argb32) format = QImage::Format_ARGB32;
    else if (m_geometry.layout == screen::PixelLayout::Xrgb32) format = QImage::Format_RGB32;
    // No copy: the image reads the shared buffer directly.
    const QImage view(m_buffers[index].data, m_geometry.width, m_geometry.height, m_geometry.stride, format);
    QImage img = view;
    if (m_pacer.scale() == pacing::FramePacer::kScaleHalf) {
        const int w = m_geometry.width / 2 < 1 ? 1 : m_geometry.width / 2;
        const int h = m_geometry.height / 2 < 1 ? 1 : m_geometry.height / 2;
        img = view.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    if (m_heldTransform == LIPSTICK_RECORDER_TRANSFORM_Y_INVERTED) img = img.mirrored(false, true);
    *width = img.width();
    *height = img.height();
    return encodeJpegToFit(img, kStartQuality, m_maxJpegBytes, jpeg, 0);
}

// The content of buffer index goes to the client. The frame is only announced after the pacing
// state says it is in flight, so that a slot may acknowledge it at once.
bool Capture::sendFrame(int index, quint64 hash)
{
    QByteArray jpeg;
    int w = 0, h = 0;
    if (!encode(index, &jpeg, &w, &h)) { fail(EncodeFailed); return false; }
    const quint32 number = m_pacer.frameSent();
    m_sentHash = hash;
    m_haveSent = true;
    if (m_held == index) m_held = -1;
    emit frameReady(number, w, h, jpeg);
    return true;
}

void Capture::acknowledge(quint32 number)
{
    if (!m_active) return;
    if (m_pacer.acknowledge(number) == pacing::AckResult::EncodeHeld && m_held >= 0) {
        const int b = m_held;
        sendFrame(b, m_heldHash);
        if (!m_active) return;
    }
    arm();
}

} // namespace flyingfish
