// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001: flow control of the screen stream, kept free of Qt and of pixels so that every
// sequence of events can be tested on the host. One frame is in flight at a time; while it is
// unacknowledged only the newest screen content is kept (no queue).
#pragma once

#include <cstdint>

namespace flyingfish {
namespace pacing {

// What the capture code does with a screen frame the compositor just delivered.
enum class FrameDecision : uint8_t {
    Skip,   // nothing to send (inactive, or identical to what the client already has)
    Encode, // encode it now, then call frameSent()
    Hold    // a frame is in flight: keep this one as the newest, discard any older held one
};

// What the capture code does after an acknowledgement.
enum class AckResult : uint8_t {
    Ignored,    // wrong number, nothing in flight, or inactive: no state changed
    Accepted,   // the frame in flight is done; nothing is waiting
    EncodeHeld  // the frame in flight is done; encode the held content now, then call frameSent()
};

class FramePacer {
public:
    static const unsigned kScaleFull = 100;
    static const unsigned kScaleHalf = 50;

    // lastNumber: the number the next frame follows; 0 gives 1 as the first.
    explicit FramePacer(uint32_t lastNumber = 0);

    // A new client, or a restart: nothing is in flight, a frame is wanted at once. Frame
    // numbers continue, so that a late acknowledgement of the previous client does not match.
    void start();
    // Capture ends: everything is forgotten and the scale returns to 100.
    void stop();
    bool active() const { return m_active; }

    // Only 100 and 50 are accepted. A change wants a frame at once; the same value does nothing.
    bool setScale(unsigned percent);
    unsigned scale() const { return m_scale; }

    // changed: the content differs from the last frame that was sent.
    FrameDecision onScreenFrame(bool changed);

    // Call after a frame was encoded for sending; returns its number (never 0).
    uint32_t frameSent();

    AckResult acknowledge(uint32_t number);

    // True once after start() or a scale change: the compositor must be asked to redraw, because
    // a still screen would otherwise never produce the frame that is wanted.
    bool takeRepaint();

    // The picture changed shape (new compositor setup): a frame is wanted at once, the frame in
    // flight stays in flight.
    void wantFrame();

    bool inFlight() const { return m_inFlight; }
    uint32_t inFlightNumber() const { return m_number; }
    bool held() const { return m_held; }

private:
    bool m_active;
    bool m_inFlight;
    bool m_held;    // newest content waits for the acknowledgement
    bool m_forced;  // the next frame is sent even if identical (new client, scale change)
    bool m_repaint;
    unsigned m_scale;
    uint32_t m_number;     // number of the frame in flight, or of the last one sent
};

} // namespace pacing
} // namespace flyingfish
