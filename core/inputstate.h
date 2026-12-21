// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-SEC-006: state of the injected contacts and keys, and the input events that
// follow from each change. No device and no Qt here. Every value is checked again, whatever the
// protocol decoder already refused.
#pragma once

#include <cstddef>
#include <cstdint>

namespace flyingfish {
namespace input {

const int kContacts = 11;      // contacts 0 to 10
const int kNamedKeys = 13;     // values 1 to 13 of the protocol
const int kMaxTrackingId = 65535;

struct Event {
    uint16_t type;
    uint16_t code;
    int32_t value;
};

// Events of one change; large enough for the largest one (release of every key, then a character).
struct Events {
    static const size_t kCapacity = 64;
    Event item[kCapacity];
    size_t count;

    Events() : count(0) {}
    void add(uint16_t type, uint16_t code, int32_t value);
    void sync();
};

enum class Result : uint8_t {
    Ok,
    Ignored,   // valid values that do not fit the state: nothing is injected
    OutOfRange, // nothing is injected
    Refused     // a combination that is never injected
};

// Whether a device can be made for a screen of this size.
bool validScreen(int width, int height);

// 0..65535 across the picture to the pixels 0..size-1.
int32_t toDevice(uint32_t value, int32_t size);

// Type B multitouch.
class TouchState {
public:
    TouchState();

    // Sets the screen size and forgets all contacts. False for a size that is not accepted.
    bool configure(int width, int height);

    // phase: protocol value (down, move, up, cancel).
    Result apply(int contact, int phase, int x, int y, Events *out);

    void releaseAll(Events *out);
    bool anyActive() const;

private:
    void lift(int contact, Events *out);

    int m_width;
    int m_height;
    int m_nextId;
    bool m_active[kContacts];
};

class KeyState {
public:
    KeyState();

    // key, action and modifiers: protocol values. The modifiers are pressed before the key and
    // released after it; a release uses the modifiers of the press. Backspace is refused while
    // Ctrl and Alt would both be down: the compositor restarts on that combination.
    Result key(int key, int action, int modifiers, Events *out);

    // One printable ASCII character on a "us" layout. Held keys are released first, so that they
    // cannot change what is typed.
    Result character(int c, Events *out);

    // Ctrl+V. Held keys are released first.
    void paste(Events *out);

    void releaseAll(Events *out);
    bool anyHeld() const;

private:
    void release(int key, Events *out);

    bool m_held[kNamedKeys + 1];
    uint8_t m_mods[kNamedKeys + 1];
    int m_modCount[3];
};

// Key code and Shift of a printable ASCII character (0x20 to 0x7E) on a "us" layout.
bool asciiKey(int c, uint16_t *code, bool *shift);

// Every key code the keyboard can emit; returns their number. No other key is declared.
size_t declaredKeys(uint16_t *out, size_t capacity);

} // namespace input
} // namespace flyingfish
