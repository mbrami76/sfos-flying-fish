// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001, REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-002, REQ-SEC-006: encoder and decoder of
// the messages between page, net and helper. No exceptions, no allocation; decoded views point
// into the caller's input buffer.
#pragma once

#include <cstddef>
#include <cstdint>

#include "protocol_limits.h"

namespace flyingfish {
namespace protocol {

enum class MsgType : uint8_t {
    Auth = 0x01,
    Touch = 0x02,
    Key = 0x03,
    Text = 0x04,
    FrameAck = 0x05,
    StreamSettings = 0x06,
    TextReset = 0x07,
    Orientation = 0x08,
    StatusRequest = 0x09,
    AuthResult = 0x81,
    Frame = 0x82,
    TextMode = 0x83,
    TextRejected = 0x84,
    Bye = 0x85,
    Status = 0x86,
    ClientConnected = 0xC1,
    ClientGone = 0xC2,
    Close = 0xC3
};

// Who sends to whom. The link-only types exist only in the two link directions, so a browser
// that sends one is refused by the direction check.
enum class Direction : uint8_t { PageToHelper = 0, HelperToPage = 1, NetToHelper = 2, HelperToNet = 3 };

enum class State : uint8_t { NotAuthenticated = 0, Authenticated = 1 };

enum class DecodeError : uint8_t {
    Ok = 0,
    Empty,
    TooLarge,
    UnknownType,
    WrongDirection,
    WrongState,
    OutOfRange,
    Truncated,
    TrailingBytes,
    BadUtf8,
    BadImage
};

enum AuthResultCode { AuthOk = 0, AuthWrongPassword = 1, AuthRateLimited = 2, AuthBusy = 3, AuthBadVersion = 4 };
enum TouchPhase { TouchDown = 0, TouchMove = 1, TouchUp = 2, TouchCancel = 3 };
enum KeyCode {
    KeyEnter = 1, KeyBackspace, KeyDelete, KeyTab, KeyEscape, KeyLeft, KeyRight, KeyUp, KeyDown,
    KeyHome, KeyEnd, KeyPageUp, KeyPageDown, KeyLast = KeyPageDown
};
enum KeyAction { KeyDownAction = 0, KeyUpAction = 1 };
enum KeyModifier { ModShift = 1, ModCtrl = 2, ModAlt = 4 };
enum TextModeCode { TextUnicode = 0, TextAscii = 1 };
enum TextModeReason { ReasonNone = 0, ReasonSetting = 1, ReasonPasteRefused = 2 };
enum OrientationCode { OrientationOwn = 0, OrientationPortrait = 1, OrientationLandscape = 2 };
enum ByeReason { ByeStopped = 0, ByeProtocolError = 1, ByeShuttingDown = 2 };
enum ClientFlag { ClientPaired = 1 };

enum NetworkKind { NetworkNone = 0, NetworkWifi = 1, NetworkUsb = 2, NetworkMobile = 3, NetworkOther = 4 };
enum ChargingCode { Discharging = 0, Charging = 1, Full = 2, NotCharging = 3 };

const uint8_t kUnknownByte = 255;
const uint32_t kUnknownSize = 0xFFFFFFFFu;

// REQ-SEC-007: the whole content of STATUS, numbers and codes only. Sizes are in MiB; a kind of
// network is 0 down, 1 up or unknown (the phone has none of that kind).
struct PhoneStatus {
    uint32_t dataFree, dataTotal, systemFree, systemTotal, memoryUsed, memoryTotal;
    uint8_t cpu, battery, charging, wifi, usb, mobile, other, signal;
    uint8_t carrier; // NetworkKind of the link to the page, NetworkNone when it cannot be told

    PhoneStatus()
        : dataFree(kUnknownSize), dataTotal(kUnknownSize), systemFree(kUnknownSize), systemTotal(kUnknownSize),
          memoryUsed(kUnknownSize), memoryTotal(kUnknownSize), cpu(kUnknownByte), battery(kUnknownByte),
          charging(kUnknownByte), wifi(kUnknownByte), usb(kUnknownByte), mobile(kUnknownByte),
          other(kUnknownByte), signal(kUnknownByte), carrier(NetworkNone) {}
};
const size_t kStatusBytes = 34;

// One decoded or to-be-encoded message. Only the fields of its type are used; the others stay
// zero. data and size are a view (password, text, JPEG or peer address).
struct Message {
    MsgType type;
    uint8_t version;
    uint8_t contact;
    uint8_t phase;
    uint8_t key;
    uint8_t action;
    uint8_t mods;
    uint8_t scale;
    uint8_t result;
    uint8_t mode;
    uint8_t reason;
    uint8_t flags;
    uint16_t x;
    uint16_t y;
    uint16_t width;
    uint16_t height;
    uint16_t waitSeconds;
    uint16_t count;
    uint32_t number;
    PhoneStatus status;
    const uint8_t *data;
    size_t size;

    Message();
};

bool isKnownType(uint8_t type);
const char *msgTypeName(MsgType type);
const char *decodeErrorName(DecodeError error);

// Whether a type may be received in this direction and state.
bool isAllowed(Direction dir, State state, MsgType type);

// Largest message the receiver accepts; also the limit for a link record.
size_t maxMessageSize(Direction dir, State state);

// Validates and decodes one whole message. out is only written on success.
DecodeError decode(Direction dir, State state, const uint8_t *data, size_t size, Message *out);

// Writes the message into out and returns its length, or 0 when the message is invalid or does
// not fit. The result always passes decode() of the matching direction and state.
size_t encode(const Message &msg, uint8_t *out, size_t capacity);

// Text rules shared with the callers: well formed UTF-8 without control characters (C0, DEL, C1).
bool isValidText(const uint8_t *data, size_t size);

// Text form of an IPv4 or IPv6 address, at most 46 bytes.
bool isValidPeerAddress(const uint8_t *data, size_t size);

} // namespace protocol
} // namespace flyingfish
