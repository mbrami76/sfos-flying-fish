// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002: pointer, wheel and keyboard input.
'use strict';

var FF = window.FF || {};
window.FF = FF;

// options: stage (element of the picture and its margin), keys (hidden text field),
// send(bytes), box() (displayed picture rectangle or null), rotation() (quarter turns clockwise),
// notice(text) (a short message for the user); now() and later(fn, ms) default to Date.now and
// setTimeout, and are replaced by a test clock.
FF.input = function (options) {
    var protocol = FF.protocol;
    var stage = options.stage, field = options.keys, rawSend = options.send;
    var now = options.now || function () { return Date.now(); };
    var later = options.later || function (fn, ms) { return setTimeout(fn, ms); };
    var cancel = options.cancel || function (id) { clearTimeout(id); };
    var DOWN = 0, MOVE = 1, UP = 2, CANCEL = 3;
    var NAMED = {
        Enter: 1, Backspace: 2, Delete: 3, Tab: 4, Escape: 5, ArrowLeft: 6, ArrowRight: 7,
        ArrowUp: 8, ArrowDown: 9, Home: 10, End: 11, PageUp: 12, PageDown: 13
    };
    var enabled = false;
    var contacts = new Map();   // contact -> {last, pending, end}
    var pointers = new Map();   // pointerId -> contact
    var keys = new Map();       // physical key -> {code, mods}
    var gesture = null;         // synthetic swipe or pinch of the wheel
    var animation = 0;
    var composing = false;

    // Text and keys of the keyboard go through one queue that sends them no faster than the phone
    // takes them (REQ-SEC-005 limits the messages of a session, and the phone holds only a few
    // texts). The time the phone needs is an estimate: about 60 characters a second at best, 27 ms a character were measured in a long note (taken as 30); a text with
    // other characters than ASCII goes through the clipboard, which takes longer.
    var MAX_PASTE_BYTES = 4096;
    var MS_PER_CHARACTER = 30, MS_PER_PASTE = 1000, MS_PER_KEY_MESSAGE = 10, HEADROOM_MS = 100;
    var outbox = [], busyUntil = 0, outboxTimer = 0;

    function textCost(string) {
        var characters = Array.from(string).length;
        var cost = characters * MS_PER_CHARACTER;
        return /[^\u0020-\u007e]/.test(string) ? Math.max(cost, MS_PER_PASTE) : cost;
    }

    function pumpOutbox() {
        outboxTimer = 0;
        while (outbox.length) {
            var t = now();
            var wait = busyUntil - t - HEADROOM_MS;
            if (wait > 0) {
                outboxTimer = later(pumpOutbox, wait);
                return;
            }
            var item = outbox.shift();
            busyUntil = Math.max(busyUntil, t) + item.cost;
            rawSend(item.bytes);
        }
    }

    function post(bytes, cost) {
        outbox.push({ bytes: bytes, cost: cost });
        if (!outboxTimer) pumpOutbox();
    }

    function send(bytes) { post(bytes, MS_PER_KEY_MESSAGE); }

    function dropOutbox() {
        outbox = [];
        busyUntil = 0;
        if (outboxTimer) cancel(outboxTimer);
        outboxTimer = 0;
    }

    function clamp(v, lo, hi) { return Math.min(hi, Math.max(lo, v)); }

    // Position in the view, 0 to 1 across the displayed picture, outside clamped to the edge.
    function viewPoint(event) {
        var box = options.box();
        if (!box) return null;
        return {
            u: clamp((event.clientX - box.left) / box.width, 0, 1),
            v: clamp((event.clientY - box.top) / box.height, 0, 1)
        };
    }

    // View position to position across the picture as sent.
    function wire(p) {
        var x = p.u, y = p.v;
        switch (options.rotation()) {
        case 1: x = p.v; y = 1 - p.u; break;
        case 2: x = 1 - p.u; y = 1 - p.v; break;
        case 3: x = 1 - p.v; y = p.u; break;
        }
        return [Math.round(clamp(x, 0, 1) * 65535), Math.round(clamp(y, 0, 1) * 65535)];
    }

    function sendTouch(id, phase, at) { rawSend(protocol.touch(id, phase, at[0], at[1])); }

    function schedule() {
        if (!animation) animation = requestAnimationFrame(onFrame);
    }

    function flush(id) {
        var c = contacts.get(id);
        if (!c) return;
        if (c.pending) {
            sendTouch(id, MOVE, c.pending);
            c.last = c.pending;
            c.pending = null;
        }
        if (c.end) {
            sendTouch(id, c.end.phase, c.end.at);
            contacts.delete(id);
        }
    }

    function press(id, at) {
        flush(id);
        contacts.set(id, { last: at, pending: null, end: null });
        sendTouch(id, DOWN, at);
    }

    // At most one move per contact and animation frame.
    function drag(id, at) {
        var c = contacts.get(id);
        if (!c) return;
        c.pending = at;
        schedule();
    }

    // A release waits for a move that is still pending, so that the order is kept.
    function lift(id, phase, at) {
        var c = contacts.get(id);
        if (!c) return;
        c.end = { phase: phase, at: at || c.pending || c.last };
        if (c.pending) schedule(); else flush(id);
    }

    function onFrame() {
        animation = 0;
        Array.from(contacts.keys()).forEach(flush);
        if (gesture) stepGesture();
        if (gesture) schedule();
    }

    // Pointer

    function freeContact() {
        var used = new Set(pointers.values());
        for (var id = 0; id <= 10; id++)
            if (!used.has(id)) return id;
        return null;
    }

    function onPointerDown(event) {
        event.preventDefault();
        field.focus({ preventScroll: true });
        if (!enabled) return;
        var touch = event.pointerType === 'touch';
        if (!touch && event.button !== 0) return;
        var p = viewPoint(event);
        if (!p) return;
        endGesture();
        var id = touch ? freeContact() : (Array.from(pointers.values()).indexOf(0) < 0 ? 0 : null);
        if (id === null) return;
        pointers.set(event.pointerId, id);
        try { stage.setPointerCapture(event.pointerId); } catch (e) { /* pointer already gone */ }
        press(id, wire(p));
    }

    function onPointerMove(event) {
        if (!pointers.has(event.pointerId)) return;
        var p = viewPoint(event);
        if (!p) return;
        var id = pointers.get(event.pointerId);
        // the left button was released where no event reached the page
        if (event.pointerType !== 'touch' && !(event.buttons & 1)) {
            pointers.delete(event.pointerId);
            lift(id, UP, wire(p));
            return;
        }
        drag(id, wire(p));
    }

    function finishPointer(event, phase) {
        if (!pointers.has(event.pointerId)) return;
        if (phase === UP && event.pointerType !== 'touch' && event.button !== 0) return;
        var id = pointers.get(event.pointerId);
        pointers.delete(event.pointerId);
        var p = phase === UP ? viewPoint(event) : null;
        lift(id, phase, p ? wire(p) : null);
    }

    // Wheel: a swipe (scroll) or, with Ctrl, a pinch, both away from the edges.

    function startScroll(p, du, dv) {
        var start = { u: clamp(p.u, 0.25, 0.75), v: clamp(p.v, 0.25, 0.75) };
        // a very short swipe would be taken as a tap
        var length = Math.max(Math.abs(du), Math.abs(dv));
        if (length < 0.06) {
            du *= 0.06 / length;
            dv *= 0.06 / length;
        }
        gesture = { kind: 'scroll', at: start, target: start, pointer: p, rest: { u: 0, v: 0 }, idle: 0 };
        press(10, wire(start));
        extendScroll(du, dv);
        schedule();
    }

    function extendScroll(du, dv) {
        var g = gesture;
        var u = g.target.u + g.rest.u + du, v = g.target.v + g.rest.v + dv;
        g.target = { u: clamp(u, 0.1, 0.9), v: clamp(v, 0.1, 0.9) };
        g.rest = { u: clamp(u - g.target.u, -1.5, 1.5), v: clamp(v - g.target.v, -1.5, 1.5) };
        g.idle = 0;
    }

    function pinchPoints(g) {
        return [wire({ u: g.centre.u - g.half, v: g.centre.v }),
                wire({ u: g.centre.u + g.half, v: g.centre.v })];
    }

    // The half distance is a fraction of the displayed width.
    function startPinch(p, factor) {
        var centre = { u: clamp(p.u, 0.15, 0.85), v: clamp(p.v, 0.05, 0.95) };
        var max = Math.min(centre.u, 1 - centre.u) - 0.03;
        var half = factor > 1 ? 0.06 : max;
        gesture = { kind: 'pinch', centre: centre, half: half, target: half, min: 0.04, max: max, idle: 0 };
        var points = pinchPoints(gesture);
        press(9, points[0]);
        press(10, points[1]);
        extendPinch(factor);
        schedule();
    }

    function extendPinch(factor) {
        gesture.target = clamp(gesture.target * factor, gesture.min, gesture.max);
        gesture.idle = 0;
    }

    function stepGesture() {
        var g = gesture;
        if (g.kind === 'scroll') {
            var du = g.target.u - g.at.u, dv = g.target.v - g.at.v;
            if (du || dv) {
                var part = Math.min(1, 0.06 / Math.max(Math.abs(du), Math.abs(dv)));
                g.at = part === 1 ? g.target : { u: g.at.u + du * part, v: g.at.v + dv * part };
                drag(10, wire(g.at));
                flush(10);
                return;
            }
            if (g.rest.u || g.rest.v) {
                endGesture();
                startScroll(g.pointer, g.rest.u, g.rest.v);
                return;
            }
        } else if (g.half !== g.target) {
            g.half += clamp(g.target - g.half, -0.03, 0.03);
            var points = pinchPoints(g);
            drag(9, points[0]);
            drag(10, points[1]);
            flush(9);
            flush(10);
            return;
        }
        // about 100 ms without wheel events: lift, at rest, so that nothing is flung
        if (++g.idle >= 6) endGesture();
    }

    function endGesture() {
        if (!gesture) return;
        var ids = gesture.kind === 'scroll' ? [10] : [9, 10];
        gesture = null;
        ids.forEach(function (id) { lift(id, UP, null); flush(id); });
    }

    function onWheel(event) {
        // also keeps the browser from zooming or scrolling over the picture
        event.preventDefault();
        if (!enabled || pointers.size) return;
        var box = options.box(), p = viewPoint(event);
        if (!box) return;
        var unit = event.deltaMode === 1 ? 16 : event.deltaMode === 2 ? box.height : 1;
        var dx = event.deltaX * unit, dy = event.deltaY * unit;
        if (event.ctrlKey) {
            if (!dy) return;
            var factor = Math.exp(-clamp(dy, -300, 300) * 0.002);
            if (gesture && gesture.kind !== 'pinch') endGesture();
            if (gesture) extendPinch(factor); else startPinch(p, factor);
        } else {
            // Shift turns a vertical wheel into a horizontal one in some browsers only
            if (event.shiftKey && !dx) { dx = dy; dy = 0; }
            var du = -dx / box.width, dv = -dy / box.height;
            if (!du && !dv) return;
            if (gesture && gesture.kind !== 'scroll') endGesture();
            if (gesture) extendScroll(du, dv); else startScroll(p, du, dv);
        }
    }

    // Keyboard

    function modifiers(event) {
        return (event.shiftKey ? 1 : 0) | (event.ctrlKey ? 2 : 0) | (event.altKey ? 4 : 0);
    }

    function onKeyDown(event) {
        if (!enabled || event.isComposing || event.keyCode === 229 || event.metaKey) return;
        // every other key is left to the browser: text arrives as input, shortcuts keep working
        if (!Object.prototype.hasOwnProperty.call(NAMED, event.key)) return;
        event.preventDefault();
        var id = event.code || event.key;
        if (keys.has(id)) return;   // the phone repeats a held key by itself
        var held = { code: NAMED[event.key], mods: modifiers(event) };
        keys.set(id, held);
        send(protocol.key(held.code, 0, held.mods));
    }

    function onKeyUp(event) {
        var id = event.code || event.key;
        var held = keys.get(id);
        if (!held) return;
        event.preventDefault();
        keys.delete(id);
        send(protocol.key(held.code, 1, held.mods));
    }

    function tapKey(code) {
        send(protocol.key(code, 0, 0));
        send(protocol.key(code, 1, 0));
    }

    // Typed, composed and pasted text: line breaks and tabs are keys, other controls are dropped.
    function sendText(value) {
        value.replace(/\r\n?/g, '\n').split(/([\n\t])/).forEach(function (part) {
            if (part === '\n') tapKey(NAMED.Enter);
            else if (part === '\t') tapKey(NAMED.Tab);
            else {
                var clean = part.replace(/[\u0000-\u001f\u007f-\u009f]/g, '');
                if (clean) {
                    var cost = textCost(clean);
                    protocol.text(clean).forEach(function (bytes) { post(bytes, cost); cost = 0; });
                }
            }
        });
    }

    // A text beyond what the phone takes at once is refused as a whole: a part of a password in a
    // field would be worse than none.
    function takeText() {
        var value = field.value;
        field.value = '';
        if (!enabled || !value) return;
        if (new TextEncoder().encode(value).length > MAX_PASTE_BYTES) {
            if (options.notice) options.notice('The text is longer than ' + MAX_PASTE_BYTES + ' bytes and was not sent.');
            return;
        }
        sendText(value);
    }

    function releaseAll() {
        pointers.clear();
        gesture = null;
        contacts.forEach(function (c, id) { sendTouch(id, CANCEL, c.last); });
        contacts.clear();
        keys.forEach(function (held) { send(protocol.key(held.code, 1, held.mods)); });
        keys.clear();
        composing = false;
        field.value = '';
    }

    stage.addEventListener('pointerdown', onPointerDown);
    stage.addEventListener('pointermove', onPointerMove);
    stage.addEventListener('pointerup', function (e) { finishPointer(e, UP); });
    stage.addEventListener('pointercancel', function (e) { finishPointer(e, CANCEL); });
    stage.addEventListener('lostpointercapture', function (e) { finishPointer(e, CANCEL); });
    stage.addEventListener('wheel', onWheel, { passive: false });
    stage.addEventListener('contextmenu', function (e) { e.preventDefault(); });
    // the browser must not start its own drag or move the focus
    stage.addEventListener('mousedown', function (e) { e.preventDefault(); });
    field.addEventListener('keydown', onKeyDown);
    window.addEventListener('keyup', onKeyUp);
    field.addEventListener('compositionstart', function () { composing = true; });
    field.addEventListener('compositionend', function () { composing = false; takeText(); });
    field.addEventListener('input', function (e) { if (!composing && !e.isComposing) takeText(); });
    window.addEventListener('blur', releaseAll);

    return {
        enable: function (on) {
            if (!on) {
                // what waits is not sent after the end of the session; keys that were sent are released
                dropOutbox();
                releaseAll();
            }
            enabled = on;
        },
        releaseAll: releaseAll,
        takeText: takeText
    };
};
