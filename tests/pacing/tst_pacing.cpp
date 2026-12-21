// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001: one frame in flight, newest content only, wrong acknowledgements ignored.
#include <cstdio>

#include "pacing.h"
#include "screen.h"

using namespace flyingfish::pacing;
using namespace flyingfish::screen;

static int g_passed = 0;
static int g_failed = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (cond) {                                                       \
            ++g_passed;                                                   \
        } else {                                                          \
            ++g_failed;                                                   \
            std::printf("FAIL!  : line %d: %s\n", __LINE__, #cond);       \
        }                                                                 \
    } while (0)

static FramePacer started()
{
    FramePacer p;
    p.start();
    return p;
}

// Delivers the frame that the new client waits for and sends it.
static uint32_t sendFirst(FramePacer &p)
{
    CHECK(p.onScreenFrame(true) == FrameDecision::Encode);
    return p.frameSent();
}

static void testInactive()
{
    FramePacer p;
    CHECK(!p.active());
    CHECK(p.onScreenFrame(true) == FrameDecision::Skip);
    CHECK(p.acknowledge(1) == AckResult::Ignored);
    CHECK(!p.takeRepaint());
    p.start();
    p.stop();
    CHECK(p.onScreenFrame(true) == FrameDecision::Skip);
    CHECK(!p.takeRepaint());
}

static void testFirstFrame()
{
    FramePacer p = started();
    CHECK(p.takeRepaint());
    CHECK(!p.takeRepaint()); // only once
    // a still screen: the frame that the repaint produces is identical to an older one, yet sent
    CHECK(p.onScreenFrame(false) == FrameDecision::Encode);
    CHECK(p.frameSent() == 1);
    CHECK(p.inFlight());
    // afterwards identical frames are not sent
    CHECK(p.acknowledge(1) == AckResult::Accepted);
    CHECK(p.onScreenFrame(false) == FrameDecision::Skip);
    CHECK(p.onScreenFrame(true) == FrameDecision::Encode);
}

static void testOneInFlight()
{
    FramePacer p = started();
    const uint32_t n = sendFirst(p);
    // many changes while unacknowledged: nothing is encoded, only one is held, no queue
    for (int i = 0; i < 100; ++i) {
        CHECK(p.onScreenFrame(true) == FrameDecision::Hold);
        CHECK(p.inFlightNumber() == n);
    }
    CHECK(p.held());
    CHECK(p.acknowledge(n) == AckResult::EncodeHeld);
    CHECK(!p.held());
    CHECK(!p.inFlight());
    const uint32_t m = p.frameSent();
    CHECK(m == n + 1);
    // nothing else is waiting: the next acknowledgement just completes
    CHECK(p.acknowledge(m) == AckResult::Accepted);
    CHECK(!p.inFlight());
}

static void testWrongAndRepeatedAck()
{
    FramePacer p = started();
    CHECK(p.acknowledge(1) == AckResult::Ignored); // nothing in flight yet
    const uint32_t n = sendFirst(p);
    CHECK(p.onScreenFrame(true) == FrameDecision::Hold);
    const uint32_t wrong[] = {0, n + 1, n - 1, 0xFFFFFFFFu, 12345};
    for (unsigned i = 0; i < sizeof wrong / sizeof wrong[0]; ++i) {
        CHECK(p.acknowledge(wrong[i]) == AckResult::Ignored);
        CHECK(p.inFlight() && p.held() && p.inFlightNumber() == n);
    }
    CHECK(p.acknowledge(n) == AckResult::EncodeHeld);
    // the same number again, before and after the next frame was sent
    CHECK(p.acknowledge(n) == AckResult::Ignored);
    const uint32_t m = p.frameSent();
    CHECK(p.acknowledge(n) == AckResult::Ignored);
    CHECK(p.inFlight() && p.inFlightNumber() == m);
    CHECK(p.acknowledge(m) == AckResult::Accepted);
    CHECK(p.acknowledge(m) == AckResult::Ignored);
}

static void testBackToSameContent()
{
    FramePacer p = started();
    const uint32_t n = sendFirst(p);
    CHECK(p.onScreenFrame(true) == FrameDecision::Hold);
    // the screen returns to what the client shows: the held frame is dropped
    CHECK(p.onScreenFrame(false) == FrameDecision::Skip);
    CHECK(!p.held());
    CHECK(p.acknowledge(n) == AckResult::Accepted);
}

static void testScaleChange()
{
    FramePacer p;
    CHECK(p.scale() == 100);
    CHECK(!p.setScale(0));
    CHECK(!p.setScale(75));
    CHECK(!p.setScale(200));
    CHECK(p.scale() == 100);
    p.start();
    p.takeRepaint();
    const uint32_t n = sendFirst(p);
    CHECK(p.acknowledge(n) == AckResult::Accepted);
    CHECK(!p.takeRepaint());

    CHECK(p.setScale(100));        // same value: nothing
    CHECK(!p.takeRepaint());
    CHECK(p.onScreenFrame(false) == FrameDecision::Skip);

    CHECK(p.setScale(50));
    CHECK(p.scale() == 50);
    CHECK(p.takeRepaint());
    CHECK(p.onScreenFrame(false) == FrameDecision::Encode); // still screen, new scale: sent anyway
    const uint32_t m = p.frameSent();
    CHECK(p.onScreenFrame(false) == FrameDecision::Skip);

    // change while a frame is in flight: the frame at the new scale waits for the acknowledgement
    CHECK(p.setScale(100));
    CHECK(p.takeRepaint());
    CHECK(p.onScreenFrame(false) == FrameDecision::Hold);
    CHECK(p.onScreenFrame(false) == FrameDecision::Hold);
    CHECK(p.acknowledge(m) == AckResult::EncodeHeld);
    const uint32_t k = p.frameSent();
    CHECK(p.onScreenFrame(false) == FrameDecision::Skip); // forced flag was consumed
    CHECK(p.acknowledge(k) == AckResult::Accepted);

    // two changes in flight: the last value counts, and one frame follows
    const uint32_t a = (p.onScreenFrame(true), p.frameSent());
    CHECK(p.setScale(50));
    CHECK(p.setScale(100));
    CHECK(p.scale() == 100);
    CHECK(p.onScreenFrame(false) == FrameDecision::Hold);
    CHECK(p.acknowledge(a) == AckResult::EncodeHeld);
}

static void testScaleBeforeStartAndStop()
{
    FramePacer p;
    CHECK(p.setScale(50));
    CHECK(!p.takeRepaint()); // not active: nothing to repaint
    p.start();
    CHECK(p.scale() == 50);
    CHECK(p.takeRepaint());
    p.stop();
    CHECK(p.scale() == 100); // a setting of one client does not outlive it
}

static void testNewClientWhileInFlight()
{
    FramePacer p = started();
    const uint32_t n = sendFirst(p);
    CHECK(p.onScreenFrame(true) == FrameDecision::Hold);
    p.start(); // another client takes over
    CHECK(!p.inFlight() && !p.held());
    CHECK(p.takeRepaint());
    CHECK(p.acknowledge(n) == AckResult::Ignored); // late acknowledgement of the old client
    CHECK(p.onScreenFrame(false) == FrameDecision::Encode);
    const uint32_t m = p.frameSent();
    CHECK(m != n);
    CHECK(p.acknowledge(n) == AckResult::Ignored);
    CHECK(p.acknowledge(m) == AckResult::Accepted);
}

static void testStopWhileInFlight()
{
    FramePacer p = started();
    const uint32_t n = sendFirst(p);
    CHECK(p.onScreenFrame(true) == FrameDecision::Hold);
    p.stop();
    CHECK(!p.inFlight() && !p.held());
    CHECK(p.acknowledge(n) == AckResult::Ignored);
    CHECK(p.onScreenFrame(true) == FrameDecision::Skip);
    p.start();
    CHECK(p.onScreenFrame(false) == FrameDecision::Encode);
}

static void testWantFrame()
{
    FramePacer p;
    p.wantFrame();
    CHECK(!p.takeRepaint()); // inactive
    p.start();
    p.takeRepaint();
    const uint32_t n = sendFirst(p);
    p.wantFrame();
    CHECK(p.takeRepaint());
    CHECK(p.inFlight() && p.inFlightNumber() == n);
    CHECK(p.onScreenFrame(false) == FrameDecision::Hold);
    CHECK(p.acknowledge(n) == AckResult::EncodeHeld);
}

static void testNumbers()
{
    FramePacer p = started();
    uint32_t last = 0;
    for (int i = 0; i < 1000; ++i) {
        CHECK(p.onScreenFrame(true) == FrameDecision::Encode);
        const uint32_t n = p.frameSent();
        CHECK(n == last + 1);
        CHECK(p.acknowledge(n) == AckResult::Accepted);
        last = n;
    }
    // the wrap skips 0
    FramePacer q(0xFFFFFFFEu);
    q.start();
    q.onScreenFrame(true);
    CHECK(q.frameSent() == 0xFFFFFFFFu);
    CHECK(q.acknowledge(0xFFFFFFFFu) == AckResult::Accepted);
    q.onScreenFrame(true);
    CHECK(q.frameSent() == 1);
    CHECK(q.acknowledge(0) == AckResult::Ignored);
}

// A random mix of events against a simple model of the rules.
static void testRandom()
{
    unsigned seed = 12345;
    FramePacer p = started();
    bool inFlight = false, held = false, forced = true;
    uint32_t number = 0;
    for (int i = 0; i < 200000; ++i) {
        seed = seed * 1103515245u + 12345u;
        const unsigned r = (seed >> 16) % 6;
        if (r < 2) {
            const bool changed = (seed >> 8) & 1;
            const FrameDecision d = p.onScreenFrame(changed);
            const bool need = changed || forced;
            if (!need) { CHECK(d == FrameDecision::Skip); held = false; }
            else if (!inFlight) { CHECK(d == FrameDecision::Encode); held = false; number = p.frameSent(); inFlight = true; forced = false; }
            else { CHECK(d == FrameDecision::Hold); held = true; }
        } else if (r < 4) {
            const uint32_t n = (seed >> 9) % 3 == 0 ? number : number + ((seed >> 5) & 7);
            const AckResult a = p.acknowledge(n);
            if (inFlight && n == number) {
                inFlight = false;
                if (held) {
                    CHECK(a == AckResult::EncodeHeld);
                    held = false; number = p.frameSent(); inFlight = true; forced = false;
                } else {
                    CHECK(a == AckResult::Accepted);
                }
            } else {
                CHECK(a == AckResult::Ignored);
            }
        } else if (r == 4) {
            // the model does not track the scale, so a frame decision without a change shows the real flag
            p.setScale((seed >> 7) & 1 ? 50 : 100);
            const bool real = p.onScreenFrame(false) != FrameDecision::Skip;
            if (real) {
                if (!inFlight) { number = p.frameSent(); inFlight = true; forced = false; held = false; }
                else { held = true; forced = true; }
            } else { forced = false; held = false; }
        } else {
            CHECK(p.inFlight() == inFlight);
            CHECK(p.held() == held);
        }
        CHECK(!(p.held() && !p.inFlight())); // a held frame always has a frame in flight
    }
}

static void testScreen()
{
    ScreenGeometry g;
    // the values the compositor of the emulator and of the phone deliver
    CHECK(checkSetup(720, 1600, 2880, kFormatCompositorRgba, &g) == SetupCheck::Ok);
    CHECK(g.width == 720 && g.height == 1600 && g.stride == 2880 && g.bytes == 2880u * 1600u);
    CHECK(g.layout == PixelLayout::Rgba8888);
    CHECK(checkSetup(1032, 2272, 4128, kFormatCompositorRgba, &g) == SetupCheck::Ok);
    CHECK(checkSetup(100, 100, 400, kFormatArgb8888, &g) == SetupCheck::Ok && g.layout == PixelLayout::Argb32);
    CHECK(checkSetup(100, 100, 400, kFormatXrgb8888, &g) == SetupCheck::Ok && g.layout == PixelLayout::Xrgb32);
    CHECK(checkSetup(100, 100, 416, kFormatXrgb8888, &g) == SetupCheck::Ok); // padded rows
    CHECK(checkSetup(1, 1, 4, kFormatArgb8888, &g) == SetupCheck::Ok);

    // size
    CHECK(checkSetup(0, 10, 40, kFormatArgb8888, &g) == SetupCheck::BadSize);
    CHECK(checkSetup(10, 0, 40, kFormatArgb8888, &g) == SetupCheck::BadSize);
    CHECK(checkSetup(-1, 10, 40, kFormatArgb8888, &g) == SetupCheck::BadSize);
    CHECK(checkSetup(10, -5, 40, kFormatArgb8888, &g) == SetupCheck::BadSize);
    CHECK(checkSetup(kMaxDimension + 1, 10, 4 * (kMaxDimension + 1), kFormatArgb8888, &g) == SetupCheck::BadSize);
    CHECK(checkSetup(10, kMaxDimension + 1, 40, kFormatArgb8888, &g) == SetupCheck::BadSize);
    CHECK(checkSetup(0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, kFormatArgb8888, &g) == SetupCheck::BadSize);
    // stride
    CHECK(checkSetup(100, 100, 399, kFormatArgb8888, &g) == SetupCheck::BadStride);
    CHECK(checkSetup(100, 100, 0, kFormatArgb8888, &g) == SetupCheck::BadStride);
    CHECK(checkSetup(100, 100, -400, kFormatArgb8888, &g) == SetupCheck::BadStride);
    CHECK(checkSetup(100, 100, 402, kFormatArgb8888, &g) == SetupCheck::BadStride); // not a multiple of 4
    CHECK(checkSetup(100, 100, 0x7FFFFFFC, kFormatArgb8888, &g) == SetupCheck::BadStride);
    CHECK(checkSetup(100, 100, 4 * 100 * 2 + 4, kFormatArgb8888, &g) == SetupCheck::BadStride);
    // format
    CHECK(checkSetup(100, 100, 400, 0x1234, &g) == SetupCheck::BadFormat);
    CHECK(checkSetup(100, 100, 400, -1, &g) == SetupCheck::BadFormat);
    CHECK(checkSetup(100, 100, 400, 2, &g) == SetupCheck::BadFormat);
    // total size
    CHECK(checkSetup(kMaxDimension, kMaxDimension, 4 * kMaxDimension, kFormatArgb8888, &g) == SetupCheck::TooLarge);
    CHECK(checkSetup(8192, 2048, 4 * 8192, kFormatArgb8888, &g) == SetupCheck::Ok); // exactly the limit
    CHECK(checkSetup(8192, 2049, 4 * 8192, kFormatArgb8888, &g) == SetupCheck::TooLarge);
    // a refused setup leaves the result untouched
    ScreenGeometry keep;
    checkSetup(10, 10, 40, kFormatArgb8888, &keep);
    CHECK(checkSetup(0, 0, 0, 0, &keep) != SetupCheck::Ok && keep.width == 10);
}

int main()
{
    testInactive();
    testFirstFrame();
    testOneInFlight();
    testWrongAndRepeatedAck();
    testBackToSameContent();
    testScaleChange();
    testScaleBeforeStartAndStop();
    testNewClientWhileInFlight();
    testStopWhileInFlight();
    testWantFrame();
    testNumbers();
    testRandom();
    testScreen();
    std::printf("Totals: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
