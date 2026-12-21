// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001
#include "jpegencode.h"

#include <QtCore/QBuffer>
#include <QtGui/QImageWriter>

namespace flyingfish {

namespace {

bool encodeOnce(const QImage &img, int quality, QByteArray *out)
{
    out->clear();
    QBuffer buffer(out);
    if (!buffer.open(QIODevice::WriteOnly)) return false;
    QImageWriter writer(&buffer, "jpeg");
    writer.setQuality(quality);
    return writer.write(img);
}

int lowerQuality(int q)
{
    if (q > 10) return q - 10 < 10 ? 10 : q - 10;
    if (q > 5) return 5;
    return 1;
}

} // namespace

bool encodeJpegToFit(const QImage &img, int startQuality, int maxBytes, QByteArray *out, int *usedQuality)
{
    if (!out) return false;
    out->clear();
    if (img.isNull() || maxBytes <= 0) return false;
    // The encoder writes RGB; converting here once avoids a conversion per attempt.
    const QImage rgb = img.format() == QImage::Format_RGB888 ? img : img.convertToFormat(QImage::Format_RGB888);
    int q = startQuality < 1 ? 1 : (startQuality > 100 ? 100 : startQuality);
    for (;;) {
        if (!encodeOnce(rgb, q, out)) { out->clear(); return false; }
        if (out->size() <= maxBytes) {
            if (usedQuality) *usedQuality = q;
            return true;
        }
        if (q <= 1) { out->clear(); return false; }
        q = lowerQuality(q);
    }
}

} // namespace flyingfish
