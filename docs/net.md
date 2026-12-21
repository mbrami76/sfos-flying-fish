# Network part

`sfos-flying-fish-net` serves the page over HTTPS, takes the WebSocket on `/ws` and passes protocol messages between the browser and `helper`. It has no device rights. The messages are those of [protocol.md](protocol.md).

## Listening

- One TCP port, 8443, for HTTPS and WebSocket. There is no plaintext listener and no redirect.
- The port is open only while the link to `helper` is up. When the link goes down all listeners are closed; they open again when it is back.
- One socket per address of the configured interfaces (`usb0` and `wlan0`). Addresses are read again every second: a new one is served, a removed one is closed with its connections. Never a wildcard or loopback address.
- A connection from a loopback address or from an address of the phone itself is closed at once.
- If an address cannot be bound when the listeners are opened for the first time, the program ends.

## TLS

- TLS 1.2 or 1.3, no compression, no renegotiation, no session resumption.
- TLS 1.2: `ECDHE-ECDSA` with AES-128-GCM, AES-256-GCM or ChaCha20-Poly1305. TLS 1.3: the three suites with the same ciphers. Key exchange: X25519, P-256, P-384.
- The certificate is ECDSA P-256, self-signed, made at the first start and never renewed. Key and certificate are in one file of mode 0600 in a folder of mode 0700. The SHA-256 fingerprint is in a separate file of mode 0644 in a folder of mode 0755.
- A key file that cannot be read is reported and never replaced.

## HTTP

| Request | Answer |
|---|---|
| GET or HEAD of `/`, `/style.css`, `/app.js` | 200 |
| GET or HEAD of `/favicon.ico` | 204 |
| any other path | 404 |
| any other method | 405 |
| GET `/ws` with a correct handshake | 101 |

The page files are read once at start. Every answer but 101 has these headers and closes the connection:

```
Content-Security-Policy: default-src 'self'; frame-ancestors 'none'
X-Content-Type-Options: nosniff
Referrer-Policy: no-referrer
Cache-Control: no-store
```

`Strict-Transport-Security` is not sent: the certificate is self-signed.

The connection is closed without an answer for: a request that is not `HTTP/1.1`, line ends other than CR LF, control or non-ASCII characters, more than 8 KiB of request line and headers, more than 32 headers, a missing or repeated `Host`, a request body (`Content-Length` other than 0, `Transfer-Encoding`, `Expect`) or bytes behind the request.

A request whose `Host` is not an address the program listens on, written as an IP literal with the port, is refused: a host name or a forwarded port does not reach the page. The answer is status 421 with `Content-Type: text/plain`, `Content-Length`, `Connection: close` and the headers above, one fixed line, "Open this page by the address shown on the phone.", and nothing taken from the request. `HEAD` gets no body. The connection counts towards the same limits and is logged as refused.

## WebSocket

- The handshake needs version 13, a key of 16 bytes, `Upgrade: websocket`, `Connection: upgrade` and an `Origin` equal to `https://` followed by the `Host` value. Offered extensions are ignored, so none is used. A request for a subprotocol is refused.
- Frames from the browser must be masked, unfragmented and in the shortest length form. The announced length is checked before any payload is stored: 64 bytes before the login succeeded, 8192 bytes afterwards.
- Each protocol message to the browser is one binary frame.

| Close code | Cause |
|---|---|
| 1000 | end after a failed login, `BYE` or `CLOSE` |
| 1001 | the link to `helper` is down, an address was removed, or no pong |
| 1002 | broken frame or protocol message |
| 1003 | text frame |
| 1007 | close reason that is not UTF-8 |
| 1009 | frame longer than the limit |

## Connections

| Limit | Value |
|---|---|
| connections | 8 in total, 4 per peer address |
| TCP connection to the end of the upgrade | 10 s |
| upgrade to the first `AUTH` | 10 s |
| `AUTH` passed on to its result | 10 s, then the link is closed |
| ping | every 5 s; dead after 10 s without pong |
| closing connection | dropped after 5 s |
| data waiting for a browser that does not read | 4 MiB, then dropped |

A browser fetches the files of a page at once, one connection each. The page needs two besides itself, `style.css` and `app.js`, so that it also loads while another tab of the same computer holds a session. `app.js` is served as `protocol.js`, `input.js` and `app.js` joined.

## Sessions

- One login attempt at a time is passed to `helper`, in the order of arrival. Others wait in `net`. Rate limiting is done by `helper`, so parallel connections do not add guesses.
- `helper` sees one client at a time: `CLIENT_CONNECTED` and `AUTH` when an attempt is passed on, `CLIENT_GONE` when that client ends, whether after a failed attempt or at the end of a session. A connection that has not sent `AUTH` is never announced.
- A browser that leaves while its attempt is at `helper` is reported gone after the result arrived, so that a late result cannot be taken for the result of the next attempt.
- While a session is open, another `AUTH` is answered with `AUTH_RESULT` busy by `net` and is not passed on. Logins that were waiting when a session began get the same answer.
- Nothing but `AUTH` is accepted before the result; anything else ends the connection with `BYE` protocol error.
- A session without pong is closed and reported gone; the next login takes its place.
- After a login result other than ok, the next attempt is passed on only once `helper` has sent `CLOSE` for the refused one. A second result in between closes the link.
- When the link goes down, logins and open sessions get `BYE` shutting down.
- Messages of a session that ended and are still on the link are dropped.

## Link

A Unix stream socket, by default `/run/sfos-flying-fish/link.sock`; `helper` listens. The user and group of the other end are checked. Every message from `helper` is decoded and validated; an invalid one closes the link. The link is tried again every second.

## Settings

`--key value` on the command line, or `--config FILE` with lines `key=value`. Unknown keys are refused.

| Key | Default |
|---|---|
| `interfaces` | `usb0,wlan0` |
| `web-dir` | `/usr/share/sfos-flying-fish/web` |
| `cert-dir` | `/var/lib/sfos-flying-fish-net/tls` |
| `public-dir` | `/var/lib/sfos-flying-fish-net/public` |
| `link-socket` | `/run/sfos-flying-fish/link.sock` |
| `helper-uid` | 100000 |
| `helper-gid` | the group `privileged` |

## Log

Lines on standard error, built from fixed event names, numbers and validated addresses. Request lines, headers, paths, passwords, text and frames are never written. Reasons of `connection-refused`: 1 total limit, 2 limit per address, 3 address of the phone, 4 bad request, 5 wrong `Host` or handshake, 6 time limit, 7 bad WebSocket frame, 8 wrong peer on the link.

## Tests

`tests/net` runs on the host. `tests/emulator/net` holds a stand-in for `helper` and a client that runs on the PC against the emulator; it is built only with `CONFIG+=emutests`.

```
python3 -B tests/emulator/net/test_net.py BUILD-DIR
```
