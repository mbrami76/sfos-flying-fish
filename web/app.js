// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001, REQ-FUNC-003, REQ-UX-001, REQ-SEC-001, REQ-SEC-002: connection, picture, toolbar.
'use strict';

(function () {
    var protocol = FF.protocol;
    var MARGIN = 24;            // free space around the picture, for drags that start at an edge
    var SCALE_KEY = 'ff.scale';
    var BYE = ['Stopped on the phone.', 'The phone reported a protocol error.',
               'The phone is shutting down.'];

    function byId(id) { return document.getElementById(id); }
    var login = byId('login'), loginMessage = byId('login-message'), passwordField = byId('password');
    var connectButton = byId('connect'), viewer = byId('viewer'), stage = byId('stage');
    var canvas = byId('screen'), keys = byId('keys'), qualityButton = byId('quality');
    var panel = byId('panel'), phoneButton = byId('phone');
    var modeLabel = byId('mode'), notice = byId('notice'), retryButton = byId('retry-clipboard');
    var orientationButton = byId('orientation');

    var socket = null;
    var authenticated = false;
    var secret = null;          // the password: in memory only, never stored or logged
    var rotation = 0;
    var orientation = 0;        // of the phone: 0 its own setting, 1 portrait, 2 landscape
    var ORIENTATION = ['Orientation: own', 'Orientation: portrait', 'Orientation: landscape'];
    var picture = null;         // size of the last frame
    var shown = null;           // displayed rectangle relative to the stage
    var heldAck = null;
    var nextFrame = null, decoding = false;
    var noticeTimer = 0, waitTimer = 0;

    function loadScale() {
        try {
            return localStorage.getItem(SCALE_KEY) === '50' ? 50 : 100;
        } catch (e) {
            return 100;
        }
    }
    var scale = loadScale();

    function send(bytes) {
        if (socket && socket.readyState === WebSocket.OPEN) socket.send(bytes);
    }

    var input = FF.input({
        stage: stage,
        keys: keys,
        send: function (bytes) { if (authenticated) send(bytes); },
        notice: function (text) { showNotice(text); },
        rotation: function () { return rotation; },
        box: function () {
            if (!shown) return null;
            var origin = stage.getBoundingClientRect();
            return {
                left: origin.left + shown.left, top: origin.top + shown.top,
                width: shown.width, height: shown.height
            };
        }
    });

    // REQ-UX-001: the largest size that fits, proportions kept, in any of the four rotations.
    function layout() {
        shown = null;
        if (!picture || viewer.hidden) return;
        var turned = rotation % 2 === 1;
        var across = turned ? picture.height : picture.width;
        var down = turned ? picture.width : picture.height;
        var room = { width: stage.clientWidth, height: stage.clientHeight };
        var factor = Math.min(Math.max(1, room.width - 2 * MARGIN) / across,
                              Math.max(1, room.height - 2 * MARGIN) / down);
        shown = { width: across * factor, height: down * factor };
        shown.left = (room.width - shown.width) / 2;
        shown.top = (room.height - shown.height) / 2;
        canvas.style.width = picture.width * factor + 'px';
        canvas.style.height = picture.height * factor + 'px';
        canvas.style.transform = 'translate(-50%, -50%) rotate(' + rotation * 90 + 'deg)';
    }

    // REQ-FUNC-005: the phone overview. The phone sends values only while the panel is open.
    var DASH = '\u2013';
    var CHARGING = ['on battery', 'charging', 'full', 'not charging'];
    var LINK = ['', 'Wi-Fi', 'USB', 'mobile data', 'other network'];

    // SI units; the phone counts in MiB
    function gigabytes(mib) { return (mib * 1048576 / 1e9).toFixed(1); }

    // text null: unknown. part is the filled share of the bar, 0 to 1.
    function item(name, text, part) {
        var value = byId('v-' + name), bar = byId('b-' + name);
        value.textContent = text === null ? DASH : text;
        value.title = text === null ? 'Not available' : '';
        if (bar) bar.style.width = text === null || part === null ? '0' : Math.round(part * 100) + '%';
    }

    function sizes(name, amount, total, label) {
        var known = amount !== null && total !== null && total > 0;
        item(name, known ? gigabytes(amount) + ' GB ' + label + ' ' + gigabytes(total) + ' GB' : null,
             known ? (label === 'free of' ? total - amount : amount) / total : null);
    }

    function link(name, up, signal) {
        var text = up === null ? null : up ? 'on' : 'off';
        if (up && signal !== undefined && signal !== null) text += ', signal ' + signal + ' %';
        item(name, text, up && signal !== undefined && signal !== null ? signal / 100 : null);
    }

    // s is a whole STATUS message, or empty for "nothing yet": the panel is never half drawn.
    function showStatus(s) {
        function get(key) { return s[key] === undefined ? null : s[key]; }
        sizes('data', get('dataFree'), get('dataTotal'), 'free of');
        sizes('system', get('systemFree'), get('systemTotal'), 'free of');
        sizes('memory', get('memoryUsed'), get('memoryTotal'), 'used of');
        var cpu = get('cpu'), battery = get('battery'), charging = get('charging');
        item('cpu', cpu === null ? null : cpu + ' %', cpu === null ? null : cpu / 100);
        item('battery', battery === null ? null :
             battery + ' %' + (charging === null ? '' : ', ' + CHARGING[charging]),
             battery === null ? null : battery / 100);
        link('wifi', get('wifi'), get('signal'));
        link('usb', get('usb'));
        link('mobile', get('mobile'));
        link('other', get('other'));
        item('carrier', s.carrier ? LINK[s.carrier] : null, null);
    }

    function setPanel(open) {
        if (open === !panel.hidden) return;
        input.releaseAll();
        showStatus({});
        panel.hidden = !open;
        phoneButton.setAttribute('aria-expanded', String(open));
        if (authenticated) send(protocol.statusRequest(open));
    }

    function setMessage(text) { loginMessage.textContent = text; }

    function showNotice(text) {
        notice.textContent = text;
        clearTimeout(noticeTimer);
        noticeTimer = setTimeout(function () { notice.textContent = ''; }, 5000);
    }

    function stopWait() {
        clearInterval(waitTimer);
        waitTimer = 0;
        connectButton.disabled = false;
    }

    function startWait(seconds) {
        stopWait();
        var until = Date.now() + seconds * 1000;
        function tick() {
            var left = Math.ceil((until - Date.now()) / 1000);
            if (left > 0) {
                setMessage('Too many attempts. Wait ' + left + ' s.');
            } else {
                stopWait();
                setMessage('Enter the password shown on the phone.');
            }
        }
        connectButton.disabled = true;
        waitTimer = setInterval(tick, 250);
        tick();
    }

    function showLogin(message) {
        secret = null;
        setPanel(false);
        input.enable(false);
        viewer.hidden = true;
        login.hidden = false;
        setMessage(message);
        passwordField.value = '';
        passwordField.focus();
    }

    function resetPicture() {
        picture = null;
        shown = null;
        heldAck = null;
        nextFrame = null;
        canvas.hidden = true;
        modeLabel.textContent = 'Text: -';
        retryButton.hidden = true;
        notice.textContent = '';
    }

    // Forgets the socket first, so that none of its later events counts.
    function drop() {
        var old = socket;
        input.enable(false);
        socket = null;
        authenticated = false;
        nextFrame = null;
        heldAck = null;
        if (old) old.close();
    }

    function end(message) {
        drop();
        showLogin(message);
    }

    function protocolError() { end('Connection closed: invalid data from the server.'); }

    function connect() {
        var mine;
        authenticated = false;
        try {
            // REQ-SEC-001: encrypted only
            mine = new WebSocket('wss://' + location.host + '/ws');
        } catch (e) {
            end('Cannot connect.');
            return;
        }
        socket = mine;
        mine.binaryType = 'arraybuffer';
        mine.onopen = function () {
            if (socket === mine) send(protocol.auth(secret));
        };
        mine.onmessage = function (event) {
            if (socket !== mine) return;
            if (!(event.data instanceof ArrayBuffer)) { protocolError(); return; }
            var result = protocol.decode('h2p', authenticated, new Uint8Array(event.data));
            if (result.error) protocolError();
            else handle(result.message);
        };
        mine.onclose = function () {
            if (socket !== mine) return;
            var wasAuthenticated = authenticated;
            drop();
            if (wasAuthenticated && secret !== null) {
                // one new attempt after a network drop; a failure of it ends at the login
                showNotice('Connection lost. Reconnecting...');
                connect();
            } else {
                showLogin('Connection failed or lost.');
            }
        };
    }

    function handle(message) {
        switch (message.type) {
        case 'AUTH_RESULT':
            onAuthResult(message);
            break;
        case 'FRAME':
            nextFrame = message;
            if (!decoding) decodeFrames();
            break;
        case 'TEXT_MODE':
            modeLabel.textContent = message.mode === 0 ? 'Text: Unicode' :
                message.reason === 1 ? 'Text: ASCII only (set on the phone)' :
                    'Text: ASCII only (paste refused)';
            // only a refused paste can be undone from here
            retryButton.hidden = !(message.mode === 1 && message.reason === 2);
            break;
        case 'TEXT_REJECTED':
            showNotice(message.count === 1 ? '1 character was not typed.' :
                message.count + ' characters were not typed.');
            break;
        case 'STATUS':
            if (!panel.hidden) showStatus(message.status);
            break;
        case 'BYE':
            end(BYE[message.reason]);
            break;
        }
    }

    function onAuthResult(message) {
        switch (message.result) {
        case 0:
            authenticated = true;
            login.hidden = true;
            viewer.hidden = false;
            input.enable(true);
            send(protocol.streamSettings(scale));
            // the phone put its own setting back at the end of the last session
            orientation = 0;
            showOrientation();
            // still open after a lost connection: ask again
            showStatus({});
            if (!panel.hidden) send(protocol.statusRequest(true));
            layout();
            keys.focus({ preventScroll: true });
            break;
        case 1:
            end('Wrong password.');
            break;
        case 2:
            end('');
            startWait(message.wait);
            break;
        case 3:
            end('Busy: another computer is connected.');
            break;
        default:
            end('The phone does not support this version of the page. Reload the page.');
        }
    }

    // Decode, draw, then acknowledge; a hidden page holds the acknowledgement.
    async function decodeFrames() {
        decoding = true;
        while (nextFrame) {
            var frame = nextFrame, from = socket, bitmap = null;
            nextFrame = null;
            try {
                bitmap = await createImageBitmap(new Blob([frame.data], { type: 'image/jpeg' }));
            } catch (e) { /* handled below */ }
            if (socket !== from) {
                if (bitmap) bitmap.close();
                continue;
            }
            if (!bitmap || bitmap.width !== frame.width || bitmap.height !== frame.height) {
                protocolError();
                continue;
            }
            if (canvas.width !== frame.width || canvas.height !== frame.height) {
                canvas.width = frame.width;
                canvas.height = frame.height;
            }
            canvas.getContext('2d').drawImage(bitmap, 0, 0);
            bitmap.close();
            canvas.hidden = false;
            picture = { width: frame.width, height: frame.height };
            layout();
            if (document.hidden) heldAck = frame.number;
            else send(protocol.frameAck(frame.number));
        }
        decoding = false;
    }

    function submit() {
        if (socket || connectButton.disabled) return;
        // a copied password often brings blanks with it, which would cost an attempt
        var value = passwordField.value.trim();
        if (!value) return;
        if (!protocol.auth(value)) {
            setMessage('The password is too long.');
            return;
        }
        secret = value;
        passwordField.value = '';
        resetPicture();
        setMessage('Connecting...');
        connect();
    }

    function showOrientation() { orientationButton.textContent = ORIENTATION[orientation]; }

    function showScale() { qualityButton.textContent = 'Quality ' + scale + ' %'; }

    connectButton.addEventListener('click', submit);
    passwordField.addEventListener('keydown', function (event) {
        if (event.key === 'Enter' && !event.isComposing) submit();
    });
    qualityButton.addEventListener('click', function () {
        scale = scale === 100 ? 50 : 100;
        try { localStorage.setItem(SCALE_KEY, String(scale)); } catch (e) { /* not remembered */ }
        showScale();
        send(protocol.streamSettings(scale));
    });
    byId('rotate').addEventListener('click', function () {
        input.releaseAll();
        rotation = (rotation + 1) % 4;
        layout();
    });
    // REQ-FUNC-004: the phone turns its screen; the picture keeps its shape, so the view turns too.
    orientationButton.addEventListener('click', function () {
        input.releaseAll();
        orientation = (orientation + 2) % 3;    // own setting, landscape, portrait
        send(protocol.orientation(orientation));
        rotation = orientation === 2 ? 3 : 0;
        showOrientation();
        layout();
    });
    retryButton.addEventListener('click', function () { send(protocol.textReset()); });
    byId('fullscreen').addEventListener('click', function () {
        if (document.fullscreenElement) document.exitFullscreen();
        else document.documentElement.requestFullscreen().catch(function () {
            showNotice('Full screen is not available.');
        });
    });
    byId('disconnect').addEventListener('click', function () {
        input.releaseAll();
        end('Disconnected.');
    });
    phoneButton.addEventListener('click', function () { setPanel(panel.hidden); });
    byId('panel-close').addEventListener('click', function () {
        setPanel(false);
        keys.focus({ preventScroll: true });
    });
    // While the panel is open, Escape closes it and is not sent to the phone.
    document.addEventListener('keydown', function (event) {
        if (event.key !== 'Escape' || panel.hidden || viewer.hidden) return;
        event.preventDefault();
        event.stopPropagation();
        setPanel(false);
        keys.focus({ preventScroll: true });
    }, true);
    // the keyboard goes back to the phone after a toolbar button
    byId('toolbar').addEventListener('click', function () {
        if (!viewer.hidden) keys.focus({ preventScroll: true });
    });
    document.addEventListener('keydown', function (event) {
        if (!viewer.hidden && event.target === document.body) keys.focus({ preventScroll: true });
    });
    document.addEventListener('visibilitychange', function () {
        if (document.hidden) {
            input.releaseAll();
        } else if (heldAck !== null) {
            send(protocol.frameAck(heldAck));
            heldAck = null;
        }
    });
    window.addEventListener('pagehide', function () { input.releaseAll(); });
    new ResizeObserver(layout).observe(stage);

    showScale();
    passwordField.focus();
}());
