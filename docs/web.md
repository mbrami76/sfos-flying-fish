# Web page

The page in `web/` shows the phone screen in a browser and sends touch and keyboard input back. It is plain HTML, CSS and JavaScript: no framework, no build step, no external resource, no inline script or style. It is made to run under the content security policy `default-src 'self'`. The messages are those of [protocol.md](protocol.md).

| File | Content |
|---|---|
| `index.html` | login and viewer |
| `style.css` | layout |
| `protocol.js` | decoding and encoding of the page's messages |
| `input.js` | pointer, wheel and keyboard |
| `app.js` | connection, picture, toolbar |

The phone serves the three scripts as one, under the name `app.js`.

## Connection

The page connects to `wss://<address of the page>/ws` and nothing else. A connection is opened when a password is submitted, because the time to authenticate is limited.

The password is sent as typed, without blanks before and after it, and kept only in memory. It is not written to storage, to the address or to the console. The field is a plain text field outside any form, so that the browser is not invited to save it; the typed characters are visible.

| Event | What the page does |
|---|---|
| wrong password | shows it, asks again; the refused password is not sent again |
| rate limited | shows the remaining seconds and blocks the button until they passed |
| busy, unsupported version | shows it, asks again |
| `BYE` | shows the reason, asks again |
| connection lost after authentication | one new connection with the password in memory; if that fails, asks again |
| connection lost before authentication | asks again |
| malformed, oversize or unexpected message, text message, image that cannot be decoded or has another size than announced | closes the connection, asks again |

A connection that dies without being closed (for example when a network silently disappears) is noticed only when the browser gives it up; the protocol has no keep-alive.

## Picture

Each frame is decoded, drawn and then acknowledged. While the tab is hidden the acknowledgement is held, so the phone stops sending frames, and it is sent when the tab is visible again.

The picture is as large as the window allows without distortion, with a free margin around it and no scrollbars. It can be turned in steps of 90 degrees; pointer positions follow.

## Pointer

- The left mouse button is contact 0. Touch pointers use contacts 0 to 10. A cancelled pointer is sent as cancel.
- A drag that starts in the margin starts at the picture edge, which gives the edge swipes of the phone. Positions outside the picture are clamped to it.
- At most one move per contact is sent per animation frame.
- The wheel is a swipe against the wheel direction, kept between 10 % and 90 % of the picture. A long movement continues in further swipes.
- Ctrl and wheel is a pinch with two contacts centred on the pointer; close to an edge the centre is moved inwards so that both contacts fit. The browser does not zoom over the picture.

## Keyboard

- Enter, Backspace, Delete, Tab, Escape, the arrows, Home, End, PageUp and PageDown are sent as `KEY` with Shift, Ctrl and Alt. A held key is sent once; the phone repeats it.
- Typed, composed (input methods, dead keys) and pasted text is sent as `TEXT`. A text of more than 4096 bytes is refused as a whole with a notice, and nothing of it is sent. Line breaks and tabs are sent as keys, other control characters (C0, DEL, C1) are dropped.
- Text and keys are queued and sent no faster than the phone takes them: 30 ms for a character, 1000 ms for a text that goes through the clipboard, 10 ms for a key message, with at most 100 ms of work in front of the phone. Typing by hand is not delayed. Touches are not queued. When the phone refuses a text, the page shows the notice and does not send it again.
- Other keys and shortcuts stay with the browser. Keys that the browser or the system reserves do not reach the page; in full screen, Escape leaves full screen.
- Tab goes to the phone, so the toolbar is used with the pointer.

All contacts and keys are released when the window loses the focus, the tab is hidden or the page disconnects.

## Toolbar

| Control | Effect |
|---|---|
| Quality | 100 % or 50 %, sent as `STREAM_SETTINGS`; remembered by the browser, the only stored value |
| Rotate | turns the view by 90 degrees |
| Orientation: ... | each press sets the phone to landscape, portrait, then its own setting (`ORIENTATION`), and turns the view to match; applications that support one orientation only do not turn, "Rotate" then corrects the view |
| Full screen | enters or leaves full screen |
| Phone | opens or closes the overview panel (`STATUS_REQUEST`) |
| Disconnect | releases everything and closes the connection |
| Text | the mode last reported by `TEXT_MODE`; `-` until the first report |
| Try clipboard again | shown while the mode is ASCII because of a refused paste; sends `TEXT_RESET` |
| notice | characters not typed (`TEXT_REJECTED`), connection state |

In ASCII mode, shown as "ASCII only", accented Latin letters arrive on the phone as plain letters and typographic quotes, dashes and the ellipsis as their ASCII signs. Other characters outside ASCII, such as the euro sign or emoji, are left out and counted in the notice.

## Overview panel

A panel on the right, closed at the start: free and total storage (user data and system), memory used, processor load, battery, Wi-Fi with its signal, USB, mobile data, other network and the kind of link that carries the page. Sizes are in GB (10^9 bytes). An unknown value is a dash with the title "Not available". The picture shrinks by the width of the panel (260 px); in a window narrower than 740 px the panel covers the right part of the picture instead. The panel closes with its button, the toolbar button or Escape; while it is open, Escape is not sent to the phone. Nothing is stored in the browser.

## Tests

```
python3 -B tests/web/test_web.py
```

The tests need Python 3, `openssl` and Chromium. `tests/web/fake_phone.py` serves the page over TLS with a certificate made for the run and answers on `/ws` as the test says. Setting `FF_SHOTS` to a folder also writes screenshots.
