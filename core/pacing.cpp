// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001
#include "pacing.h"

namespace flyingfish {
namespace pacing {

FramePacer::FramePacer(uint32_t lastNumber)
    : m_active(false), m_inFlight(false), m_held(false), m_forced(false), m_repaint(false),
      m_scale(kScaleFull), m_number(lastNumber)
{
}

void FramePacer::start()
{
    m_active = true;
    m_inFlight = false;
    m_held = false;
    m_forced = true;
    m_repaint = true;
}

void FramePacer::stop()
{
    m_active = false;
    m_inFlight = false;
    m_held = false;
    m_forced = false;
    m_repaint = false;
    m_scale = kScaleFull;
}

bool FramePacer::setScale(unsigned percent)
{
    if (percent != kScaleFull && percent != kScaleHalf) return false;
    if (percent == m_scale) return true;
    m_scale = percent;
    if (m_active) {
        m_forced = true;
        m_repaint = true;
    }
    return true;
}

FrameDecision FramePacer::onScreenFrame(bool changed)
{
    if (!m_active) return FrameDecision::Skip;
    if (!changed && !m_forced) {
        // The screen went back to what the client shows: a held frame is obsolete.
        m_held = false;
        return FrameDecision::Skip;
    }
    if (!m_inFlight) {
        m_held = false;
        return FrameDecision::Encode;
    }
    m_held = true;
    return FrameDecision::Hold;
}

uint32_t FramePacer::frameSent()
{
    // 0 is never used, so that "no frame" cannot be mistaken for a number after the wrap.
    m_number = m_number == 0xFFFFFFFFu ? 1 : m_number + 1;
    m_inFlight = true;
    m_forced = false;
    m_held = false;
    return m_number;
}

AckResult FramePacer::acknowledge(uint32_t number)
{
    if (!m_active || !m_inFlight || number != m_number) return AckResult::Ignored;
    m_inFlight = false;
    if (m_held) {
        m_held = false;
        return AckResult::EncodeHeld;
    }
    return AckResult::Accepted;
}

void FramePacer::wantFrame()
{
    if (!m_active) return;
    m_forced = true;
    m_repaint = true;
}

bool FramePacer::takeRepaint()
{
    const bool r = m_repaint;
    m_repaint = false;
    return r;
}

} // namespace pacing
} // namespace flyingfish
