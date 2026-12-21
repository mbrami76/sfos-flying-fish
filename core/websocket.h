// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006, REQ-COMP-001: the server side of RFC 6455, strict. Data messages are never
// fragmented. The announced length is checked against the limit before any payload is stored.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace flyingfish {
namespace net {

enum WebSocketOpcode { OpText = 1, OpBinary = 2, OpClose = 8, OpPing = 9, OpPong = 10 };

enum CloseCode {
    CloseNormal = 1000,
    CloseGoingAway = 1001,
    CloseProtocol = 1002,
    CloseUnsupported = 1003,
    CloseBadData = 1007,
    CloseTooBig = 1009
};

std::string webSocketAccept(const std::string &key);
bool isValidWebSocketKey(const std::string &key); // base64 of 16 bytes

class FrameParser {
public:
    enum Result { NeedMore, Frame, Error };

    // capacity is the highest limit that setLimit may select.
    explicit FrameParser(size_t capacity);

    // Highest payload accepted for the frames whose header is not complete yet.
    void setLimit(size_t limit);

    // Consumes input up to the end of one frame. After Error every further call fails.
    Result push(const uint8_t *data, size_t size, size_t *consumed);

    // Valid after Frame, until the next call. A close frame has a checked payload.
    int opcode() const { return m_header[0] & 0x0F; }
    const uint8_t *payload() const { return m_payload.empty() ? 0 : &m_payload[0]; }
    size_t size() const { return m_payload.size(); }

    // Close code to answer an error with.
    int errorCode() const { return m_error; }

private:
    bool checkHeader();
    bool checkClose();
    Result fail(int code);

    std::vector<uint8_t> m_payload;
    size_t m_capacity;
    size_t m_limit;
    uint8_t m_header[14];
    size_t m_headerFill;
    size_t m_headerSize;
    size_t m_length;
    bool m_complete;
    int m_error;
};

// Header of an unmasked, unfragmented frame to the browser; returns its length (2 to 10).
size_t serverFrameHeader(int opcode, size_t length, uint8_t out[10]);
std::string serverFrame(int opcode, const uint8_t *data, size_t size);

} // namespace net
} // namespace flyingfish
