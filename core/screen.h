// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001, REQ-COMP-003, REQ-SEC-006: the compositor announces size, stride and pixel
// format of the screen buffers; nothing about the screen is fixed in the program, but the
// announced values are never trusted before they pass these checks.
#pragma once

#include <cstddef>
#include <cstdint>

namespace flyingfish {
namespace screen {

// Largest side of a frame; the frame message carries 16 bits per side.
const int32_t kMaxDimension = 16384;
// Largest shared buffer (64 MiB); a phone screen needs about 10 MB.
const size_t kMaxBufferBytes = 64u * 1024u * 1024u;

// Values of the format field as the compositor sends it.
const int32_t kFormatArgb8888 = 0;
const int32_t kFormatXrgb8888 = 1;
// The compositor of the Sailfish OS releases in use sends this fourcc for bytes in the order
// red, green, blue, alpha.
const int32_t kFormatCompositorRgba = 0x34324152;

enum class PixelLayout : uint8_t {
    Rgba8888, // bytes R, G, B, A
    Argb32,   // 32-bit word with alpha in the top byte (bytes B, G, R, A on little-endian)
    Xrgb32    // same, alpha ignored
};

struct ScreenGeometry {
    int32_t width;
    int32_t height;
    int32_t stride;
    PixelLayout layout;
    size_t bytes; // stride * height
    ScreenGeometry() : width(0), height(0), stride(0), layout(PixelLayout::Rgba8888), bytes(0) {}
};

enum class SetupCheck : uint8_t { Ok, BadSize, BadStride, BadFormat, TooLarge };

// Checks the values of a setup event. On anything but Ok, out is left untouched.
SetupCheck checkSetup(int32_t width, int32_t height, int32_t stride, int32_t format, ScreenGeometry *out);

} // namespace screen
} // namespace flyingfish
