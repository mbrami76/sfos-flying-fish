# Architecture

## Parts

| Part | Runs as | Does |
|---|---|---|
| `helper` (C++/Qt 5.6) | system service as `defaultuser`, group `privileged`, supplementary `net_bt_admin` | screen capture, encoding, touch and key injection, clipboard, password check, rate limit, D-Bus control |
| `net` (C++/Qt 5.6) | system service, dedicated account `phonemirror`, no extra groups | TLS, HTTPS page, WebSocket, protocol parsing |
| `app` (Silica/QML) | `defaultuser`, unprivileged | start, stop, password, address, certificate fingerprint, connected state |
| `web` (HTML, JavaScript) | PC browser | display, pointer and keyboard capture |

No part runs as root. Root is needed only to install the package. `core` holds code shared by the programs.

```mermaid
flowchart LR
  web[web page] -- HTTPS / WSS --> net
  net -- local socket --> helper
  app -- D-Bus --> helper
  helper --> screen[compositor capture and input devices]
```

## Design choices

| ID | Choice | Requirements |
|---|---|---|
| DC-001 | `helper` has no network socket, `net` has no device rights; they talk over a Unix socket with peer credential check. | REQ-SEC-006 |
| DC-002 | Capture through the `lipstick_recorder` protocol of the compositor, reusing the lipstick2vnc capture code. Stride, size, format and orientation come from the compositor; a repaint is requested when a client connects. | REQ-FUNC-001, REQ-COMP-003 |
| DC-003 | JPEG frames, sent only on change, acknowledged by the client, one frame in flight. No H.264. | REQ-FUNC-001, REQ-UX-001 |
| DC-004 | Touch and keys through uinput devices created by `helper`; touch ranges are derived without reading the input devices. All contacts and keys are released on disconnect, a contact also when the browser cancels its pointer. | REQ-FUNC-002, REQ-SEC-006 |
| DC-005 | ASCII is sent as key codes of the "us" layout. While input is active the phone's keyboard layout is set to "us"; the previous setting is restored afterwards, or at the next start after a crash. Other text uses a windowless clipboard owner and Ctrl+V, with a new selection for every paste. No data request within 500 ms means a refused paste: ASCII input is selected. | REQ-FUNC-002, REQ-FUNC-003 |
| DC-014 | The PC can hold the screen in portrait or landscape through the orientation lock of the compositor, written by `helper`; the previous value is recorded and restored with the session, or at the next start after a crash. | REQ-FUNC-004, REQ-SEC-006 |
| DC-015 | The status of the phone is read by `helper` from files the device user can read (`/proc`, `/sys/class`, `statvfs`), every 2 s and only while the page asks, without D-Bus calls or further rights. "Memory used" is total minus available, so that file caches, which the system gives back on demand, do not count. The link that carries the page is the interface whose subnet holds the address of the page; the address is not sent. | REQ-FUNC-005, REQ-SEC-007, REQ-SEC-006 |
| DC-006 | One HTTPS and WSS port (8443) on `usb0` and `wlan0` only; TLS 1.2 or later, no plaintext listener. An ECDSA P-256 certificate is generated once on the phone and kept, also when the address changes; its fingerprint is shown in the app. | REQ-SEC-001, REQ-CONN-001, REQ-CONN-002, REQ-COMP-001, REQ-COMP-002 |
| DC-007 | A random password per server start is shown in the app, checked and rate limited in `helper`, which serves no frames and accepts no input on an unauthenticated channel. | REQ-SEC-002, REQ-SEC-005 |
| DC-008 | `app` starts `helper` by system D-Bus activation and stops it by method call; callers are limited to `defaultuser`. Nothing is enabled at boot. The connected state is shown by the app and a system notification. | REQ-SEC-003, REQ-SEC-004 |
| DC-009 | Installed package outside the Harbour store, licence GPL-3.0-or-later, Developer mode allowed. | REQ-PROC-001, REQ-CONN-003 |
| DC-010 | Human-readable log in the journal; never the password, typed text, clipboard or frames. | REQ-SEC-006 |
| DC-012 | Connections from the phone itself (loopback, own addresses, Android application network) are refused; one client session at a time; a failed port bind stops the start. | REQ-SEC-002, REQ-SEC-006 |
| DC-013 | Contacts from a PC touch screen are forwarded as they are. Without touch, Ctrl+wheel is a two-finger pinch centred on the pointer and the plain wheel scrolls; the zoom of the browser is suppressed over the image. | REQ-FUNC-002 |

The protocol between page and phone is a small binary protocol over WebSocket; RFB is not used.

## Text input

The text module of `helper` (`helper/text.*`, decisions in `core/textlogic.h`) takes a text of 1 to 4096 bytes of UTF-8 without control characters; anything else is refused as a whole. One text is in work at a time and at most eight wait; a text joins the last waiting one of the same kind (plain ASCII or not) while the sum stays within 4096 bytes.

- ASCII text, and every text in ASCII mode, is typed as key presses; the clipboard is not touched.
- Other text is put on the clipboard by the process itself, without a window and without any extra group. Ctrl+V follows once no request for the clipboard came for 100 ms. A request within 500 ms after Ctrl+V means the paste was taken; the clipboard is emptied 200 ms after the last request. The earlier content of the clipboard is not restored.
- Without such a request ASCII input is selected (reason "paste refused") until the session ends or the user asks to paste again; it never switches back by itself; the text is typed in its ASCII form and the number of characters left out is reported.
- A forced ASCII setting (reason "setting") never uses the clipboard.
- The ASCII form is made by a fixed table, without locale or library: letters of Latin-1 and Latin Extended-A with a diacritic become their base letter; `ß æ Æ œ Œ` become `ss ae AE oe OE`; `ø Ø đ Đ ł Ł` become `o O d D l L`; typographic quotes and guillemets become `'` or `"`; en and em dash `-`; the ellipsis `...`; the no-break space a space. Anything else outside ASCII, combining marks included, is left out and counted. The form never has more bytes than the text.
- The clipboard is also emptied when input is released. When the process ends in any way, the compositor drops the clipboard content.

The process needs a Wayland display; without one the module reports a failure and types nothing.

## Server and login

`helper` runs as a system service (see below) or is started by hand. It needs `HOME` of the device user, `XDG_RUNTIME_DIR`, a Wayland display and a session bus, and ends with `environment-missing` when one is absent. `--start-now` starts the server at once and is meant for tests.

The rules are in `core/controllogic.h` and `core/auth.h`, without Qt and with a clock given from outside; `helper/control.*` connects them to the link, capture, input and text.

- A start makes a new password of 9 characters out of 31 (a-z without i, l and o; 2-9) from the kernel random source, shown as `xxx-xxx-xxx` in a monospace font. Case is ignored and each hyphen may be typed or left out. It is kept in memory only and wiped on stop.
- The rate limit is global: three failures are free, then the wait is 1, 2, 4, 8, 16, 32 and 60 s. After 30 failures in a row the server stops and says why.
- Nothing but `AUTH` is accepted before the login succeeded. An invalid message, no login within 10 s or more than 2000 messages within one second ends the client.
- A key never overtakes a text sent before it.
- On every way out all contacts and keys are released, capture stops, waiting text is dropped and the clipboard and the keyboard layout are restored.
- The link socket accepts one connection, from the user and group of `net` only.

| Setting | Default |
|---|---|
| `--link-socket` | `/run/sfos-flying-fish/link.sock` |
| `--link-group` | the group of the folder |
| `--net-uid`, `--net-gid` | the account `phonemirror` |
| `--config FILE` | lines `key=value` with the same names |

## Services and control

| Unit | Runs as | Starts | Ends |
|---|---|---|---|
| `sfos-flying-fish-helper.service` | `defaultuser`, group `privileged`, supplementary `net_bt_admin` only, no capability | by the first call on the system bus | 60 s after the server was stopped, or was never started, with no further call |
| `sfos-flying-fish-net.path` | - | with `helper` | with `helper` |
| `sfos-flying-fish-net.service` | `phonemirror`, no other group, no capability | when the server makes its socket (`Start`) | with `helper` |

Nothing is enabled at boot. After a crash `helper` is started again with the server stopped, restores the keyboard layout and removes the socket left behind.

The interface `it.michelebrami.sfos_flying_fish` (`data/it.michelebrami.sfos_flying_fish.xml`) is on the system bus: `Start`, `Stop`, `GetStatus`, `SetForceAscii` and the signal `StatusChanged`, which carries no value. The bus policy lets only `defaultuser` call, hear it or own the name, and `helper` checks the user of every caller again. The password is in the reply to `GetStatus` only.

The caller whose `Start` began a run owns it, by its unique bus name; the reply of `Start` tells whether the caller is the owner. `helper` watches that name and stops the server, with the reason `owner-gone`, when it leaves the bus: the server runs only while the program that started it is there to show and stop it (REQ-SEC-003, REQ-SEC-004). A `Start` while the server runs does not change the owner, `Stop` from any allowed caller ends the run, and a restarted `helper` has no running server and no owner. A run started with `--start-now` has no owner. The forced ASCII setting is kept in the user's settings.

The user's default groups include more than `helper` needs, and the service manager cannot leave them out. The unit therefore gives the process `CAP_SETGID` and `CAP_SETPCAP`; before anything else `helper` sets its group list, empties the bounding set and gives up every capability, and ends if a group too many is left (`helper/privileges.*`).

## Network part

`net` is described in [net.md](net.md). The rules that need no Qt are in `core`: the request parser (`core/http.h`), the WebSocket frames (`core/websocket.h`) and the admission, login and session rules with a clock given from outside (`core/session.h`). `net/` holds the sockets, TLS by OpenSSL, the certificate and the link. The build needs `pkgconfig(openssl)`.

## Application

`app` talks to the control interface on the system bus and to nothing else of the other parts. It runs in the system's sandbox with the permissions `FlyingFish` and `Notifications`. `FlyingFish` is installed by the package (`/etc/sailjail/permissions/FlyingFish.permission`): it lets the application call the one name `it.michelebrami.sfos_flying_fish` on the system bus and receive its signals. The system asks for both permissions at the first start.

The sandbox leaves the application no network, no capability, a system call filter, no access to documents, pictures and other user folders, and only the bus names of the system's base set and of the two permissions. The other two parts are system services and are confined by their units.

| Shown | When | Why |
|---|---|---|
| short description, Start | stopped | one tap starts the server (REQ-UX-001, REQ-SEC-003) |
| why the server stopped | stopped by itself | too many failed logins, service shutting down, the application that started it ended, or "Stopped" for a reason that is not known |
| password `xxx-xxx-xxx` | running, page in front | typed on the PC (REQ-SEC-002) |
| `https://<address>:8443` | running | USB first, then Wi-Fi (the order in which `helper` reports them), at most three |
| certificate fingerprint, short and complete | running | compared with the browser warning |
| "No PC connected" or "Connected: <address>", Stop | running | REQ-SEC-004, REQ-SEC-003 |
| Type accents as plain letters (ASCII) | always | shows the state reported by `helper` (REQ-FUNC-003) |

- Everything down to Stop is sized from the screen, is independent of the system font size and fits without scrolling. The complete fingerprint and the setting follow below.
- The short fingerprint is the first and the last four bytes. A certificate made to match these 64 bits needs about 2^64 attempts; the complete fingerprint is below for a full comparison.
- The password is never a text of the user interface: it is painted character by character from a buffer that is wiped when the page is no longer in front. The copies inside the bus library are freed, not overwritten.
- The application calls `Start` only for a press of the button. A status signal, a failed call, "Try again", the return from the background and a restart of `helper` only read the status.
- A failed call is shown in one line with "Try again".
- A PC that connects is announced by a notification with its address; "PC disconnected" replaces it, and it is closed when the server stops. The cover shows only whether the server runs and whether a PC is connected.
- When the application that owns the run ends (window closed, SIGTERM, SIGHUP, SIGINT) it calls `Stop` and waits up to 2 s; an application that does not own the run leaves it. After a crash or SIGKILL of the owner `helper` stops the server. The reason is shown to an application started while `helper` still runs, that is within 60 s of the stop.

## Screen capture

The capture module of `helper` (`helper/capture.*`) is active only between `start()` and `stop()`; stopping releases the connection and the buffers. Its interface is `start`, `stop`, `setScale` (100 or 50), `acknowledge(number)` and two signals: a frame (number, width, height, JPEG) and a failure.

- The module needs the group `privileged` and no other extra group. The compositor refuses the recorder to any other client; the module then reports the failure once, releases everything and does not retry.
- Size, stride and pixel format come from the compositor and are checked before a buffer is made (`core/screen.h`). The frame buffer transform of the compositor is applied (an upside-down frame is flipped).
- Two shared buffers hold the screen content: the compositor writes into one while the newest unsent content waits in the other. They are anonymous memory files (or files in the private runtime directory removed at once), never named files in a shared folder.
- A frame is sent only when the content differs from the last one sent, or when one is requested (new client, scale change; the compositor is asked to repaint). One frame is in flight; until it is acknowledged only the newest content is kept and no queue exists. An acknowledgement with another number than the frame in flight is ignored (`core/pacing.h`).
- JPEG quality is 80; if the frame message would exceed the protocol limit the quality is lowered until it fits, otherwise the module reports a failure and sends nothing oversize.
- A blanked display produces no frames; capture continues when the display is woken.

The build needs `pkgconfig(wayland-client)` and `wayland-scanner`; the C binding of the protocol is generated at build time from `helper/protocol/lipstick-recorder.xml`, which keeps its original copyright notice. Parts of the capture code follow Lipstick2vnc (GPL-2.0-or-later) and keep its notice.

## Known limits

- Removing the virtual touch screen within about 1.5 s after it was made can crash the compositor. `helper` waits that time out before it removes it; a forced kill in that time cannot.
- After a forced end of `helper` a finger that was down can stay down for the application; in some runs the next touch ended it, in others it did not.
- Root can read the password, from the processes or by changing the bus policy.
- The application overwrites its own copies of the password. The reply buffers of the bus libraries are freed without being overwritten, and the painted characters stay in memory until the page is painted again.
- Any process of `defaultuser` can call the interface and read the password, and can take the name while `helper` is not running.
- The restrictions of the units that need the system call filter of the kernel are not verified.
- `net_bt_admin` is wider than the single input device that is needed.
- While input is active, an attached physical keyboard also types with the "us" layout.
- After a crash the phone keeps the "us" layout until the program starts again.
- A character typed at the moment the keyboard layout is changed on the phone can be wrong.
- A compromised `net` can read passwords typed by legitimate clients.
- Two devices on the same network can fill all 8 connections for up to 10 s at a time; the per-peer limit is counted per address, so one computer reachable at both an IPv4 and an IPv6 address can do this alone, with no second device needed (IPv6 addresses in the same /64 are grouped as one peer, so a host cannot multiply its share further by using more than one of its own addresses). The connection-attempt rate limit stays global and is not affected.
- Wrong passwords from a stranger count in the same rate limit as those of the legitimate user.
- Text with a character outside ASCII passes through the shared clipboard for about 0.8 s per chunk (a short settle, then the paste window, then a short linger) before the selection is cleared; another program running as the same account can read it in that time. Plain ASCII text is typed directly and never touches the clipboard.
- While the display is off or the phone is locked the connection stays; the page keeps the last picture.
- Some applications, Android applications among them, may take no paste or not allow screen capture.
- No audio and no file transfer. One PC at a time.
- A browser that reaches the phone through a port forward or by a host name is refused without a message.
- Whether a connection from the Android app network arrives from an address of the phone is not verified.
- A field that reads the clipboard and then rejects the text is not detected.
- A paste with no focused field counts as refused: ASCII input is then selected until the user resets it.
- A program that reads the clipboard by itself more than 100 ms after it is set can make a refused paste look accepted.
- Landscape orientation is not yet verified.
- Over Wi-Fi a new address brings the certificate warning back.
