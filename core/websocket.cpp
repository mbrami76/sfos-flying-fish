// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006, REQ-COMP-001
#include "websocket.h"

namespace flyingfish {
namespace net {

namespace {

uint32_t rotl(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

// SHA-1 as the handshake prescribes it; it protects nothing here.
void sha1(const std::string &in, uint8_t out[20])
{
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    std::string data = in;
    data += char(0x80);
    while (data.size() % 64 != 56) data += char(0);
    const uint64_t bits = uint64_t(in.size()) * 8;
    for (int i = 7; i >= 0; --i) data += char((bits >> (8 * i)) & 0xFF);
    for (size_t block = 0; block < data.size(); block += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = 0;
            for (int j = 0; j < 4; ++j) w[i] = (w[i] << 8) | uint8_t(data[block + 4 * i + j]);
        }
        for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
            const uint32_t t = rotl(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rotl(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    for (int i = 0; i < 20; ++i) out[i] = uint8_t(h[i / 4] >> (24 - 8 * (i % 4)));
}

const char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int base64Value(char c)
{
    for (int i = 0; i < 64; ++i)
        if (kBase64[i] == c) return i;
    return -1;
}

std::string base64(const uint8_t *d, size_t n)
{
    std::string s;
    for (size_t i = 0; i < n; i += 3) {
        const uint32_t v = (uint32_t(d[i]) << 16) | (i + 1 < n ? uint32_t(d[i + 1]) << 8 : 0)
                         | (i + 2 < n ? d[i + 2] : 0);
        s += kBase64[v >> 18];
        s += kBase64[(v >> 12) & 63];
        s += i + 1 < n ? kBase64[(v >> 6) & 63] : '=';
        s += i + 2 < n ? kBase64[v & 63] : '=';
    }
    return s;
}

bool isUtf8(const uint8_t *d, size_t n)
{
    size_t i = 0;
    while (i < n) {
        const uint8_t c = d[i++];
        if (c < 0x80) continue;
        int more;
        uint32_t v, least;
        if ((c & 0xE0) == 0xC0) { more = 1; v = c & 0x1F; least = 0x80; }
        else if ((c & 0xF0) == 0xE0) { more = 2; v = c & 0x0F; least = 0x800; }
        else if ((c & 0xF8) == 0xF0) { more = 3; v = c & 0x07; least = 0x10000; }
        else return false;
        if (size_t(more) > n - i) return false;
        for (; more; --more) {
            if ((d[i] & 0xC0) != 0x80) return false;
            v = (v << 6) | (d[i++] & 0x3F);
        }
        if (v < least || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return false;
    }
    return true;
}

} // namespace

std::string webSocketAccept(const std::string &key)
{
    uint8_t digest[20];
    sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", digest);
    return base64(digest, sizeof digest);
}

bool isValidWebSocketKey(const std::string &key)
{
    if (key.size() != 24 || key.compare(22, 2, "==") != 0) return false;
    for (size_t i = 0; i < 22; ++i)
        if (base64Value(key[i]) < 0) return false;
    return (base64Value(key[21]) & 15) == 0;
}

FrameParser::FrameParser(size_t capacity)
    : m_capacity(capacity), m_limit(capacity), m_headerFill(0), m_headerSize(2), m_length(0),
      m_complete(false), m_error(0)
{
    m_header[0] = 0;
}

void FrameParser::setLimit(size_t limit) { m_limit = limit < m_capacity ? limit : m_capacity; }

FrameParser::Result FrameParser::fail(int code)
{
    m_error = code;
    m_payload.clear();
    return Error;
}

// Checks what the first two bytes tell, then the length once it is complete.
bool FrameParser::checkHeader()
{
    const int op = m_header[0] & 0x0F;
    const bool fin = (m_header[0] & 0x80) != 0;
    const unsigned len7 = m_header[1] & 0x7F;
    if (m_headerFill == 2) {
        const bool control = op >= 8;
        if ((m_header[0] & 0x70) || !(m_header[1] & 0x80)
            || (op != OpText && op != OpBinary && op != OpClose && op != OpPing && op != OpPong)
            || !fin || (control && len7 > 125)) {
            fail(CloseProtocol);
            return false;
        }
        if (op == OpText) {
            fail(CloseUnsupported);
            return false;
        }
        m_headerSize = 2 + (len7 == 126 ? 2 : len7 == 127 ? 8 : 0) + 4;
    }
    const size_t extended = m_headerSize - 6;
    if (m_headerFill == 2 + extended) {
        uint64_t length = len7;
        if (extended) {
            length = 0;
            for (size_t i = 0; i < extended; ++i) length = (length << 8) | m_header[2 + i];
            // The shortest form is required.
            if ((extended == 2 && length < 126) || (extended == 8 && length < 65536)
                || (length >> 63)) {
                fail(CloseProtocol);
                return false;
            }
        }
        if (length > m_limit) {
            fail(CloseTooBig);
            return false;
        }
        m_length = size_t(length);
    }
    return true;
}

bool FrameParser::checkClose()
{
    if (m_payload.empty()) return true;
    if (m_payload.size() == 1) return fail(CloseProtocol), false;
    const unsigned code = (unsigned(m_payload[0]) << 8) | m_payload[1];
    const bool known = (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1014)
                    || (code >= 3000 && code <= 4999);
    if (!known) return fail(CloseProtocol), false;
    if (!isUtf8(&m_payload[0] + 2, m_payload.size() - 2)) return fail(CloseBadData), false;
    return true;
}

FrameParser::Result FrameParser::push(const uint8_t *data, size_t size, size_t *consumed)
{
    size_t i = 0;
    if (m_complete) {
        m_complete = false;
        m_headerFill = 0;
        m_headerSize = 2;
        m_payload.clear();
    }
    Result result = m_error ? Error : NeedMore;
    while (result == NeedMore) {
        if (m_headerFill >= 2 && m_headerFill == m_headerSize && m_payload.size() == m_length) {
            if ((m_header[0] & 0x0F) == OpClose && !checkClose()) {
                result = Error;
            } else {
                m_complete = true;
                result = Frame;
            }
            break;
        }
        if (i == size) break;
        if (m_headerFill < m_headerSize) {
            m_header[m_headerFill++] = data[i++];
            if (m_headerFill >= 2 && !checkHeader()) result = Error;
        } else {
            const uint8_t *mask = m_header + m_headerSize - 4;
            m_payload.push_back(uint8_t(data[i++] ^ mask[m_payload.size() & 3]));
        }
    }
    if (consumed) *consumed = i;
    return result;
}

size_t serverFrameHeader(int opcode, size_t length, uint8_t out[10])
{
    out[0] = uint8_t(0x80 | opcode);
    if (length < 126) {
        out[1] = uint8_t(length);
        return 2;
    }
    const int extended = length < 65536 ? 2 : 8;
    out[1] = uint8_t(extended == 2 ? 126 : 127);
    for (int i = 0; i < extended; ++i)
        out[2 + i] = uint8_t(uint64_t(length) >> (8 * (extended - 1 - i)));
    return size_t(2 + extended);
}

std::string serverFrame(int opcode, const uint8_t *data, size_t size)
{
    uint8_t header[10];
    std::string frame(reinterpret_cast<const char *>(header), serverFrameHeader(opcode, size, header));
    if (size) frame.append(reinterpret_cast<const char *>(data), size);
    return frame;
}

} // namespace net
} // namespace flyingfish
