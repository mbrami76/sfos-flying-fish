// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001, REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-002, REQ-SEC-006
#include "protocol.h"

#include <cstring>

namespace flyingfish {
namespace protocol {

namespace {

// One bit per (direction, state) that accepts a type: bit = direction * 2 + state, state 1 is
// authenticated. A zero mask is an unknown type.
const unsigned kP2HPre = 1u << 0, kP2HAuth = 1u << 1, kH2PPre = 1u << 2, kH2PAuth = 1u << 3;
const unsigned kN2HPre = 1u << 4, kN2HAuth = 1u << 5, kH2NPre = 1u << 6, kH2NAuth = 1u << 7;

unsigned allowedMask(uint8_t type)
{
    switch (type) {
    case 0x01: return kP2HPre | kN2HPre;
    case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: return kP2HAuth | kN2HAuth;
    case 0x81: return kH2PPre | kH2NPre;
    case 0x82: case 0x83: case 0x84: case 0x86: return kH2PAuth | kH2NAuth;
    case 0x85: return kH2PPre | kH2PAuth | kH2NPre | kH2NAuth;
    case 0xC1: return kN2HPre;
    case 0xC2: return kN2HPre | kN2HAuth;
    case 0xC3: return kH2NPre | kH2NAuth;
    default: return 0;
    }
}

unsigned directionBits(Direction dir) { return 3u << (unsigned(dir) * 2); }
unsigned stateBit(Direction dir, State state) { return 1u << (unsigned(dir) * 2 + unsigned(state)); }

unsigned be16(const uint8_t *p) { return (unsigned(p[0]) << 8) | p[1]; }
uint32_t be32(const uint8_t *p)
{
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

// A message whose layout has a fixed length.
DecodeError fixedLength(size_t size, size_t want)
{
    if (size < want) return DecodeError::Truncated;
    if (size > want) return DecodeError::TrailingBytes;
    return DecodeError::Ok;
}

bool isDigit(uint8_t c) { return c >= '0' && c <= '9'; }
bool isHex(uint8_t c) { return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

// Four decimal parts of at most three digits, value up to 255, no leading zero (a leading zero
// is read as octal by some parsers, so it is not an unambiguous address).
bool isIpv4(const uint8_t *d, size_t n)
{
    if (n < 7 || n > 15) return false;
    unsigned parts = 0;
    size_t i = 0;
    while (i < n) {
        const size_t start = i;
        unsigned value = 0;
        while (i < n && isDigit(d[i])) {
            value = value * 10 + (d[i] - '0');
            ++i;
            if (i - start > 3) return false;
        }
        const size_t digits = i - start;
        if (digits == 0 || value > 255 || (digits > 1 && d[start] == '0')) return false;
        ++parts;
        if (i == n) break;
        if (d[i] != '.') return false;
        ++i;
        if (i == n) return false;
    }
    return parts == 4;
}

bool isIpv6(const uint8_t *d, size_t n)
{
    if (n < 2) return false;
    size_t i = 0;
    unsigned groups = 0;
    bool doubleColon = false;
    if (d[0] == ':') {
        if (d[1] != ':') return false;
        doubleColon = true;
        i = 2;
        if (i == n) return true;
    }
    for (;;) {
        const size_t start = i;
        while (i < n && isHex(d[i])) ++i;
        if (i < n && d[i] == '.') {
            // an IPv4 tail takes the rest and counts as two groups
            if (!isIpv4(d + start, n - start)) return false;
            groups += 2;
            break;
        }
        const size_t digits = i - start;
        if (digits < 1 || digits > 4) return false;
        ++groups;
        if (i == n) break;
        if (d[i] != ':') return false;
        ++i;
        if (i == n) return false;
        if (d[i] == ':') {
            if (doubleColon) return false;
            doubleColon = true;
            ++i;
            if (i == n) break;
        }
    }
    return doubleColon ? groups <= 7 : groups == 8;
}

DecodeError decodeBody(const uint8_t *d, size_t size, Message *out)
{
    Message m;
    m.type = MsgType(d[0]);
    DecodeError e = DecodeError::Ok;
    switch (d[0]) {
    case 0x01: { // AUTH
        if (size < 3) return DecodeError::Truncated;
        const size_t n = d[2];
        if (n > kMaxPasswordBytes) return DecodeError::OutOfRange;
        if (size < 3 + n) return DecodeError::Truncated;
        if (size > 3 + n) return DecodeError::TrailingBytes;
        m.version = d[1];
        m.data = d + 3;
        m.size = n;
        break;
    }
    case 0x02: // TOUCH
        if ((e = fixedLength(size, 7)) != DecodeError::Ok) return e;
        if (d[1] > kMaxContact || d[2] > TouchCancel) return DecodeError::OutOfRange;
        m.contact = d[1];
        m.phase = d[2];
        m.x = uint16_t(be16(d + 3));
        m.y = uint16_t(be16(d + 5));
        break;
    case 0x03: // KEY
        if ((e = fixedLength(size, 4)) != DecodeError::Ok) return e;
        if (d[1] < KeyEnter || d[1] > KeyLast || d[2] > KeyUpAction || (d[3] & ~(ModShift | ModCtrl | ModAlt)))
            return DecodeError::OutOfRange;
        m.key = d[1];
        m.action = d[2];
        m.mods = d[3];
        break;
    case 0x04: { // TEXT
        if (size < 3) return DecodeError::Truncated;
        const size_t n = be16(d + 1);
        if (n < 1 || n > kMaxTextBytes) return DecodeError::OutOfRange;
        if (size < 3 + n) return DecodeError::Truncated;
        if (size > 3 + n) return DecodeError::TrailingBytes;
        if (!isValidText(d + 3, n)) return DecodeError::BadUtf8;
        m.data = d + 3;
        m.size = n;
        break;
    }
    case 0x05: // FRAME_ACK
        if ((e = fixedLength(size, 5)) != DecodeError::Ok) return e;
        m.number = be32(d + 1);
        break;
    case 0x06: // STREAM_SETTINGS
        if ((e = fixedLength(size, 2)) != DecodeError::Ok) return e;
        if (d[1] != 50 && d[1] != 100) return DecodeError::OutOfRange;
        m.scale = d[1];
        break;
    case 0x07: // TEXT_RESET
        if ((e = fixedLength(size, 1)) != DecodeError::Ok) return e;
        break;
    case 0x08: // ORIENTATION
        if ((e = fixedLength(size, 2)) != DecodeError::Ok) return e;
        if (d[1] > OrientationLandscape) return DecodeError::OutOfRange;
        m.mode = d[1];
        break;
    case 0x09: // STATUS_REQUEST
        if ((e = fixedLength(size, 2)) != DecodeError::Ok) return e;
        if (d[1] > 1) return DecodeError::OutOfRange;
        m.mode = d[1];
        break;
    case 0x86: { // STATUS
        if ((e = fixedLength(size, kStatusBytes)) != DecodeError::Ok) return e;
        PhoneStatus &s = m.status;
        uint32_t *const sizes[] = { &s.dataFree, &s.dataTotal, &s.systemFree, &s.systemTotal,
                                    &s.memoryUsed, &s.memoryTotal };
        for (int i = 0; i < 6; ++i) *sizes[i] = be32(d + 1 + 4 * i);
        for (int i = 0; i < 6; i += 2) // a part is never larger than its whole
            if (*sizes[i] != kUnknownSize && *sizes[i + 1] != kUnknownSize && *sizes[i] > *sizes[i + 1])
                return DecodeError::OutOfRange;
        const uint8_t *b = d + 25;
        if ((b[0] > 100 && b[0] != kUnknownByte) || (b[1] > 100 && b[1] != kUnknownByte)
            || (b[2] > NotCharging && b[2] != kUnknownByte) || (b[7] > 100 && b[7] != kUnknownByte)
            || b[8] > NetworkOther)
            return DecodeError::OutOfRange;
        for (int i = 3; i < 7; ++i)
            if (b[i] > 1 && b[i] != kUnknownByte) return DecodeError::OutOfRange;
        s.cpu = b[0]; s.battery = b[1]; s.charging = b[2]; s.wifi = b[3]; s.usb = b[4];
        s.mobile = b[5]; s.other = b[6]; s.signal = b[7]; s.carrier = b[8];
        break;
    }
    case 0x81: // AUTH_RESULT
        if (size < 2) return DecodeError::Truncated;
        if (d[1] > AuthBadVersion) return DecodeError::OutOfRange;
        if (d[1] == AuthRateLimited) {
            if ((e = fixedLength(size, 4)) != DecodeError::Ok) return e;
            m.waitSeconds = uint16_t(be16(d + 2));
            if (m.waitSeconds == 0) return DecodeError::OutOfRange;
        } else if ((e = fixedLength(size, 2)) != DecodeError::Ok) {
            return e;
        }
        m.result = d[1];
        break;
    case 0x82: { // FRAME
        if (size < 9) return DecodeError::Truncated;
        m.number = be32(d + 1);
        m.width = uint16_t(be16(d + 5));
        m.height = uint16_t(be16(d + 7));
        if (m.width == 0 || m.height == 0) return DecodeError::OutOfRange;
        const size_t n = size - 9;
        const uint8_t *j = d + 9;
        if (n < 4 || j[0] != 0xFF || j[1] != 0xD8 || j[2] != 0xFF || j[n - 2] != 0xFF || j[n - 1] != 0xD9)
            return DecodeError::BadImage;
        m.data = j;
        m.size = n;
        break;
    }
    case 0x83: // TEXT_MODE
        if ((e = fixedLength(size, 3)) != DecodeError::Ok) return e;
        if (!((d[1] == TextUnicode && d[2] == ReasonNone)
              || (d[1] == TextAscii && (d[2] == ReasonSetting || d[2] == ReasonPasteRefused))))
            return DecodeError::OutOfRange;
        m.mode = d[1];
        m.reason = d[2];
        break;
    case 0x84: // TEXT_REJECTED
        if ((e = fixedLength(size, 3)) != DecodeError::Ok) return e;
        m.count = uint16_t(be16(d + 1));
        if (m.count < 1 || m.count > kMaxTextBytes) return DecodeError::OutOfRange;
        break;
    case 0x85: // BYE
        if ((e = fixedLength(size, 2)) != DecodeError::Ok) return e;
        if (d[1] > ByeShuttingDown) return DecodeError::OutOfRange;
        m.reason = d[1];
        break;
    case 0xC1: { // CLIENT_CONNECTED
        if (size < 3) return DecodeError::Truncated;
        const size_t n = d[2];
        if (n < 1 || n > kMaxPeerAddressBytes || (d[1] & ~ClientPaired)) return DecodeError::OutOfRange;
        if (size < 3 + n) return DecodeError::Truncated;
        if (size > 3 + n) return DecodeError::TrailingBytes;
        if (!isValidPeerAddress(d + 3, n)) return DecodeError::OutOfRange;
        m.flags = d[1];
        m.data = d + 3;
        m.size = n;
        break;
    }
    case 0xC2: // CLIENT_GONE
    case 0xC3: // CLOSE
        if ((e = fixedLength(size, 1)) != DecodeError::Ok) return e;
        break;
    default:
        return DecodeError::UnknownType;
    }
    *out = m;
    return DecodeError::Ok;
}

void put16(uint8_t *p, unsigned v) { p[0] = uint8_t(v >> 8); p[1] = uint8_t(v); }
void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v & 0xFFFF); }

} // namespace

Message::Message()
    : type(MsgType::Close), version(0), contact(0), phase(0), key(0), action(0), mods(0), scale(0),
      result(0), mode(0), reason(0), flags(0), x(0), y(0), width(0), height(0), waitSeconds(0), count(0),
      number(0), data(0), size(0)
{
}

bool isKnownType(uint8_t type) { return allowedMask(type) != 0; }

const char *msgTypeName(MsgType type)
{
    switch (uint8_t(type)) {
    case 0x01: return "AUTH";
    case 0x02: return "TOUCH";
    case 0x03: return "KEY";
    case 0x04: return "TEXT";
    case 0x05: return "FRAME_ACK";
    case 0x06: return "STREAM_SETTINGS";
    case 0x07: return "TEXT_RESET";
    case 0x08: return "ORIENTATION";
    case 0x09: return "STATUS_REQUEST";
    case 0x81: return "AUTH_RESULT";
    case 0x82: return "FRAME";
    case 0x83: return "TEXT_MODE";
    case 0x84: return "TEXT_REJECTED";
    case 0x85: return "BYE";
    case 0x86: return "STATUS";
    case 0xC1: return "CLIENT_CONNECTED";
    case 0xC2: return "CLIENT_GONE";
    case 0xC3: return "CLOSE";
    default: return "UNKNOWN";
    }
}

const char *decodeErrorName(DecodeError error)
{
    switch (error) {
    case DecodeError::Ok: return "ok";
    case DecodeError::Empty: return "empty";
    case DecodeError::TooLarge: return "too-large";
    case DecodeError::UnknownType: return "unknown-type";
    case DecodeError::WrongDirection: return "wrong-direction";
    case DecodeError::WrongState: return "wrong-state";
    case DecodeError::OutOfRange: return "out-of-range";
    case DecodeError::Truncated: return "truncated";
    case DecodeError::TrailingBytes: return "trailing-bytes";
    case DecodeError::BadUtf8: return "bad-utf8";
    case DecodeError::BadImage: return "bad-image";
    }
    return "unknown";
}

bool isAllowed(Direction dir, State state, MsgType type)
{
    return (allowedMask(uint8_t(type)) & stateBit(dir, state)) != 0;
}

size_t maxMessageSize(Direction dir, State state)
{
    if (dir == Direction::HelperToPage || dir == Direction::HelperToNet)
        return kMaxHelperToPageMessage;
    return state == State::NotAuthenticated ? kMaxPreAuthMessage : kMaxPageToHelperMessage;
}

DecodeError decode(Direction dir, State state, const uint8_t *data, size_t size, Message *out)
{
    if (size == 0 || !data) return DecodeError::Empty;
    // Size first: nothing of an oversize message is looked at.
    if (size > maxMessageSize(dir, state)) return DecodeError::TooLarge;
    const unsigned mask = allowedMask(data[0]);
    if (mask == 0) return DecodeError::UnknownType;
    if (!(mask & directionBits(dir))) return DecodeError::WrongDirection;
    if (!(mask & stateBit(dir, state))) return DecodeError::WrongState;
    return decodeBody(data, size, out);
}

size_t encode(const Message &msg, uint8_t *out, size_t capacity)
{
    const uint8_t type = uint8_t(msg.type);
    size_t need = 0;
    switch (type) {
    case 0x01: if (msg.size > kMaxPasswordBytes) return 0; need = 3 + msg.size; break;
    case 0x02: need = 7; break;
    case 0x03: need = 4; break;
    case 0x04: if (msg.size > kMaxTextBytes) return 0; need = 3 + msg.size; break;
    case 0x05: need = 5; break;
    case 0x06: need = 2; break;
    case 0x07: need = 1; break;
    case 0x08: need = 2; break;
    case 0x09: need = 2; break;
    case 0x81: need = msg.result == AuthRateLimited ? 4 : 2; break;
    case 0x82: if (msg.size > kMaxHelperToPageMessage - 9) return 0; need = 9 + msg.size; break;
    case 0x83: need = 3; break;
    case 0x84: need = 3; break;
    case 0x85: need = 2; break;
    case 0x86: need = kStatusBytes; break;
    case 0xC1: if (msg.size > kMaxPeerAddressBytes) return 0; need = 3 + msg.size; break;
    case 0xC2: case 0xC3: need = 1; break;
    default: return 0;
    }
    const bool hasData = type == 0x01 || type == 0x04 || type == 0x82 || type == 0xC1;
    if (!out || need > capacity || (hasData && msg.size && !msg.data)) return 0;

    out[0] = type;
    switch (type) {
    case 0x01: out[1] = msg.version; out[2] = uint8_t(msg.size); break;
    case 0x02: out[1] = msg.contact; out[2] = msg.phase; put16(out + 3, msg.x); put16(out + 5, msg.y); break;
    case 0x03: out[1] = msg.key; out[2] = msg.action; out[3] = msg.mods; break;
    case 0x04: put16(out + 1, unsigned(msg.size)); break;
    case 0x05: put32(out + 1, msg.number); break;
    case 0x06: out[1] = msg.scale; break;
    case 0x08: out[1] = msg.mode; break;
    case 0x81: out[1] = msg.result; if (need == 4) put16(out + 2, msg.waitSeconds); break;
    case 0x82: put32(out + 1, msg.number); put16(out + 5, msg.width); put16(out + 7, msg.height); break;
    case 0x83: out[1] = msg.mode; out[2] = msg.reason; break;
    case 0x84: put16(out + 1, msg.count); break;
    case 0x85: out[1] = msg.reason; break;
    case 0x09: out[1] = msg.mode; break;
    case 0x86: {
        const PhoneStatus &s = msg.status;
        const uint32_t sizes[] = { s.dataFree, s.dataTotal, s.systemFree, s.systemTotal, s.memoryUsed, s.memoryTotal };
        for (int i = 0; i < 6; ++i) put32(out + 1 + 4 * i, sizes[i]);
        const uint8_t bytes[] = { s.cpu, s.battery, s.charging, s.wifi, s.usb, s.mobile, s.other, s.signal, s.carrier };
        std::memcpy(out + 25, bytes, sizeof bytes);
        break;
    }
    case 0xC1: out[1] = msg.flags; out[2] = uint8_t(msg.size); break;
    default: break;
    }
    if (hasData && msg.size) {
        const size_t header = type == 0x82 ? 9 : 3;
        std::memcpy(out + header, msg.data, msg.size);
    }
    // The writer is only as good as the reader: whatever it produced must decode.
    Message check;
    if (decodeBody(out, need, &check) != DecodeError::Ok) return 0;
    return need;
}

bool isValidText(const uint8_t *d, size_t n)
{
    size_t i = 0;
    while (i < n) {
        const uint8_t c = d[i];
        if (c < 0x20 || c == 0x7F) return false;
        if (c < 0x80) { ++i; continue; }
        size_t extra;
        uint8_t lo = 0x80, hi = 0xBF; // range of the first continuation byte
        if (c >= 0xC2 && c <= 0xDF) {
            extra = 1;
            if (c == 0xC2) lo = 0xA0;     // no C1 control, U+0080 to U+009F
        } else if (c >= 0xE0 && c <= 0xEF) {
            extra = 2;
            if (c == 0xE0) lo = 0xA0;     // no overlong three-byte form
            if (c == 0xED) hi = 0x9F;     // no surrogates
        } else if (c >= 0xF0 && c <= 0xF4) {
            extra = 3;
            if (c == 0xF0) lo = 0x90;     // no overlong four-byte form
            if (c == 0xF4) hi = 0x8F;     // nothing above U+10FFFF
        } else {
            return false;
        }
        if (n - i <= extra) return false;
        if (d[i + 1] < lo || d[i + 1] > hi) return false;
        for (size_t k = 2; k <= extra; ++k)
            if (d[i + k] < 0x80 || d[i + k] > 0xBF) return false;
        i += extra + 1;
    }
    return true;
}

bool isValidPeerAddress(const uint8_t *d, size_t n)
{
    if (!d || n == 0 || n > kMaxPeerAddressBytes) return false;
    for (size_t i = 0; i < n; ++i)
        if (d[i] == ':')
            return isIpv6(d, n);
    return isIpv4(d, n);
}

} // namespace protocol
} // namespace flyingfish
