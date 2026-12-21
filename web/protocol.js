// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001, REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-002: the page's side of the protocol.
'use strict';

var FF = window.FF || {};
window.FF = FF;

FF.protocol = (function () {
    var VERSION = 1;
    var MAX_PRE_AUTH = 64, MAX_PAGE = 8192, MAX_TO_PAGE = 2097152;
    var MAX_PASSWORD = 32, MAX_TEXT = 4096;

    // type: name, direction, states that accept it (bit 0 not authenticated, bit 1 authenticated)
    var TYPES = {
        0x01: ['AUTH', 'p2h', 1],
        0x02: ['TOUCH', 'p2h', 2],
        0x03: ['KEY', 'p2h', 2],
        0x04: ['TEXT', 'p2h', 2],
        0x05: ['FRAME_ACK', 'p2h', 2],
        0x06: ['STREAM_SETTINGS', 'p2h', 2],
        0x07: ['TEXT_RESET', 'p2h', 2],
        0x08: ['ORIENTATION', 'p2h', 2],
        0x09: ['STATUS_REQUEST', 'p2h', 2],
        0x81: ['AUTH_RESULT', 'h2p', 1],
        0x82: ['FRAME', 'h2p', 2],
        0x83: ['TEXT_MODE', 'h2p', 2],
        0x84: ['TEXT_REJECTED', 'h2p', 2],
        0x85: ['BYE', 'h2p', 3],
        0x86: ['STATUS', 'h2p', 2],
        0xC1: ['CLIENT_CONNECTED', 'link', 0],
        0xC2: ['CLIENT_GONE', 'link', 0],
        0xC3: ['CLOSE', 'link', 0]
    };

    function be16(d, i) { return d[i] * 256 + d[i + 1]; }
    function be32(d, i) { return be16(d, i) * 65536 + be16(d, i + 2); }

    function fixed(size, want) {
        return size < want ? 'truncated' : size > want ? 'trailing-bytes' : null;
    }

    function isValidText(d) {
        var i = 0, n = d.length;
        while (i < n) {
            var c = d[i], extra, lo = 0x80, hi = 0xBF, k;
            if (c < 0x20 || c === 0x7F) return false;
            if (c < 0x80) { i++; continue; }
            if (c >= 0xC2 && c <= 0xDF) {
                extra = 1;
                if (c === 0xC2) lo = 0xA0;
            } else if (c >= 0xE0 && c <= 0xEF) {
                extra = 2;
                if (c === 0xE0) lo = 0xA0;
                if (c === 0xED) hi = 0x9F;
            } else if (c >= 0xF0 && c <= 0xF4) {
                extra = 3;
                if (c === 0xF0) lo = 0x90;
                if (c === 0xF4) hi = 0x8F;
            } else {
                return false;
            }
            if (n - i <= extra || d[i + 1] < lo || d[i + 1] > hi) return false;
            for (k = 2; k <= extra; k++)
                if (d[i + k] < 0x80 || d[i + k] > 0xBF) return false;
            i += extra + 1;
        }
        return true;
    }

    // STATUS: six sizes in MiB, then eight byte values and the kind of the link; an unknown
    // value becomes null.
    function status(d, m) {
        var e = fixed(d.length, 34), sizes = [], i, v;
        if (e) return e;
        for (i = 0; i < 6; i++) {
            v = be32(d, 1 + 4 * i);
            sizes.push(v === 0xFFFFFFFF ? null : v);
        }
        for (i = 0; i < 6; i += 2)
            if (sizes[i] !== null && sizes[i + 1] !== null && sizes[i] > sizes[i + 1]) return 'out-of-range';
        var top = [100, 100, 3, 1, 1, 1, 1, 100], bytes = [];
        for (i = 0; i < 8; i++) {
            v = d[25 + i];
            if (v > top[i] && v !== 255) return 'out-of-range';
            bytes.push(v === 255 ? null : v);
        }
        if (d[33] > 4) return 'out-of-range';
        m.status = {
            dataFree: sizes[0], dataTotal: sizes[1], systemFree: sizes[2], systemTotal: sizes[3],
            memoryUsed: sizes[4], memoryTotal: sizes[5], cpu: bytes[0], battery: bytes[1],
            charging: bytes[2], wifi: bytes[3], usb: bytes[4], mobile: bytes[5], other: bytes[6],
            signal: bytes[7], carrier: d[33]
        };
        return null;
    }

    // Returns an error name, or null after filling m.
    function body(d, m) {
        var size = d.length, e, n;
        switch (d[0]) {
        case 0x01:
            if (size < 3) return 'truncated';
            n = d[2];
            if (n > MAX_PASSWORD) return 'out-of-range';
            if ((e = fixed(size, 3 + n))) return e;
            m.version = d[1];
            m.data = d.subarray(3);
            return null;
        case 0x02:
            if ((e = fixed(size, 7))) return e;
            if (d[1] > 10 || d[2] > 3) return 'out-of-range';
            m.contact = d[1]; m.phase = d[2]; m.x = be16(d, 3); m.y = be16(d, 5);
            return null;
        case 0x03:
            if ((e = fixed(size, 4))) return e;
            if (d[1] < 1 || d[1] > 13 || d[2] > 1 || d[3] > 7) return 'out-of-range';
            m.key = d[1]; m.action = d[2]; m.mods = d[3];
            return null;
        case 0x04:
            if (size < 3) return 'truncated';
            n = be16(d, 1);
            if (n < 1 || n > MAX_TEXT) return 'out-of-range';
            if ((e = fixed(size, 3 + n))) return e;
            if (!isValidText(d.subarray(3))) return 'bad-utf8';
            m.data = d.subarray(3);
            return null;
        case 0x05:
            if ((e = fixed(size, 5))) return e;
            m.number = be32(d, 1);
            return null;
        case 0x06:
            if ((e = fixed(size, 2))) return e;
            if (d[1] !== 50 && d[1] !== 100) return 'out-of-range';
            m.scale = d[1];
            return null;
        case 0x07:
            return fixed(size, 1);
        case 0x08:
            if ((e = fixed(size, 2))) return e;
            if (d[1] > 2) return 'out-of-range';
            m.mode = d[1];
            return null;
        case 0x09:
            if ((e = fixed(size, 2))) return e;
            if (d[1] > 1) return 'out-of-range';
            m.on = d[1] === 1;
            return null;
        case 0x86:
            return status(d, m);
        case 0x81:
            if (size < 2) return 'truncated';
            if (d[1] > 4) return 'out-of-range';
            if ((e = fixed(size, d[1] === 2 ? 4 : 2))) return e;
            m.result = d[1];
            if (d[1] === 2) {
                m.wait = be16(d, 2);
                if (m.wait === 0) return 'out-of-range';
            }
            return null;
        case 0x82:
            if (size < 9) return 'truncated';
            m.number = be32(d, 1); m.width = be16(d, 5); m.height = be16(d, 7);
            if (m.width === 0 || m.height === 0) return 'out-of-range';
            m.data = d.subarray(9);
            n = m.data.length;
            if (n < 4 || m.data[0] !== 0xFF || m.data[1] !== 0xD8 || m.data[2] !== 0xFF ||
                m.data[n - 2] !== 0xFF || m.data[n - 1] !== 0xD9) return 'bad-image';
            return null;
        case 0x83:
            if ((e = fixed(size, 3))) return e;
            if (!((d[1] === 0 && d[2] === 0) || (d[1] === 1 && (d[2] === 1 || d[2] === 2))))
                return 'out-of-range';
            m.mode = d[1]; m.reason = d[2];
            return null;
        case 0x84:
            if ((e = fixed(size, 3))) return e;
            m.count = be16(d, 1);
            if (m.count < 1 || m.count > MAX_TEXT) return 'out-of-range';
            return null;
        case 0x85:
            if ((e = fixed(size, 2))) return e;
            if (d[1] > 2) return 'out-of-range';
            m.reason = d[1];
            return null;
        }
        return 'unknown-type';
    }

    // direction is 'p2h' or 'h2p'; returns {message} or {error} with the names of the vectors.
    function decode(direction, authenticated, d) {
        if (d.length === 0) return { error: 'empty' };
        var max = direction === 'h2p' ? MAX_TO_PAGE : authenticated ? MAX_PAGE : MAX_PRE_AUTH;
        if (d.length > max) return { error: 'too-large' };
        var type = TYPES[d[0]];
        if (!type) return { error: 'unknown-type' };
        if (type[1] !== direction) return { error: 'wrong-direction' };
        if (!(type[2] & (authenticated ? 2 : 1))) return { error: 'wrong-state' };
        var message = { type: type[0] };
        var error = body(d, message);
        return error ? { error: error } : { message: message };
    }

    function withData(type, second, data) {
        var out = new Uint8Array(3 + data.length);
        out[0] = type;
        if (second === null) {
            out[1] = data.length >> 8;
            out[2] = data.length & 255;
        } else {
            out[1] = second;
            out[2] = data.length;
        }
        out.set(data, 3);
        return out;
    }

    // null when the password does not fit the message
    function auth(password) {
        var bytes = new TextEncoder().encode(password);
        return bytes.length > MAX_PASSWORD ? null : withData(0x01, VERSION, bytes);
    }

    function touch(contact, phase, x, y) {
        return new Uint8Array([0x02, contact, phase, x >> 8, x & 255, y >> 8, y & 255]);
    }

    function key(code, action, mods) { return new Uint8Array([0x03, code, action, mods]); }

    function frameAck(number) {
        var out = new Uint8Array(5);
        out[0] = 0x05;
        new DataView(out.buffer).setUint32(1, number);
        return out;
    }

    function streamSettings(scale) { return new Uint8Array([0x06, scale]); }

    function textReset() { return new Uint8Array([0x07]); }

    function statusRequest(on) { return new Uint8Array([0x09, on ? 1 : 0]); }

    // 0 the phone's own setting, 1 portrait, 2 landscape
    function orientation(value) { return new Uint8Array([0x08, value]); }

    // TEXT messages for a string without control characters, cut between code points.
    function text(string) {
        var bytes = new TextEncoder().encode(string), out = [], start = 0;
        while (start < bytes.length) {
            var end = Math.min(start + MAX_TEXT, bytes.length);
            while (end < bytes.length && (bytes[end] & 0xC0) === 0x80) end--;
            out.push(withData(0x04, null, bytes.subarray(start, end)));
            start = end;
        }
        return out;
    }

    return {
        decode: decode, auth: auth, touch: touch, key: key, text: text,
        frameAck: frameAck, streamSettings: streamSettings,
        textReset: textReset, orientation: orientation, statusRequest: statusRequest
    };
}());
