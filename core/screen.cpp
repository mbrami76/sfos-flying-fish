// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001, REQ-COMP-003, REQ-SEC-006
#include "screen.h"

namespace flyingfish {
namespace screen {

SetupCheck checkSetup(int32_t width, int32_t height, int32_t stride, int32_t format, ScreenGeometry *out)
{
    if (!out) return SetupCheck::BadSize;
    if (width < 1 || height < 1 || width > kMaxDimension || height > kMaxDimension)
        return SetupCheck::BadSize;
    PixelLayout layout;
    if (format == kFormatCompositorRgba) layout = PixelLayout::Rgba8888;
    else if (format == kFormatArgb8888) layout = PixelLayout::Argb32;
    else if (format == kFormatXrgb8888) layout = PixelLayout::Xrgb32;
    else return SetupCheck::BadFormat;
    // A row holds at least the pixels; padding beyond one more pixel row would only waste memory.
    const int64_t rowBytes = int64_t(width) * 4;
    if (stride < rowBytes || stride % 4 != 0 || stride > rowBytes * 2) return SetupCheck::BadStride;
    const uint64_t bytes = uint64_t(stride) * uint64_t(height);
    if (bytes > kMaxBufferBytes) return SetupCheck::TooLarge;
    out->width = width;
    out->height = height;
    out->stride = stride;
    out->layout = layout;
    out->bytes = size_t(bytes);
    return SetupCheck::Ok;
}

} // namespace screen
} // namespace flyingfish
