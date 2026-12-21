// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001: JPEG encoding that never exceeds the size a frame message may have.
#pragma once

#include <QtCore/QByteArray>
#include <QtGui/QImage>

namespace flyingfish {

// Encodes img (any format) as JPEG at startQuality; while the result is longer than maxBytes
// the quality is lowered in steps. Returns false when even the lowest quality does not fit or
// the encoder fails; out is then empty. usedQuality may be null.
bool encodeJpegToFit(const QImage &img, int startQuality, int maxBytes, QByteArray *out, int *usedQuality);

} // namespace flyingfish
