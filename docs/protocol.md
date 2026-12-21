# Protocol

Messages between the browser page, `net` and `helper`. The codec is in `core/protocol.h`; the constants are in `core/protocol_limits.h`; the test vectors are in `tests/protocol/vectors.txt`.

## Channels

| Channel | Between | Carrier |
|---|---|---|
| Page channel | browser page and `net` | one binary WebSocket message carries exactly one protocol message; a text message is a protocol error |
| Link | `net` and `helper` | Unix stream socket; each record is a `u32` length followed by exactly one protocol message |

`net` forwards the messages of the page channel to the link and back without changing them. `helper` checks the password, serves no frame and accepts no input before it, and treats everything from `net` as hostile: every message is decoded and validated by `helper` itself. One client is served at a time.

All integers are big-endian. Every message starts with a one-byte type; the type determines the layout. There is no padding, no optional field and no length field except where written below. A message that is shorter or longer than its layout is refused.

## Directions and states

| Direction | Sender and receiver | Carrier |
|---|---|---|
| `PageToHelper` | page to `net` | page channel |
| `HelperToPage` | `net` to page | page channel |
| `NetToHelper` | `net` to `helper` | link |
| `HelperToNet` | `helper` to `net` | link |

The link carries the page messages unchanged, plus the link-only types. A link-only type received on the page channel is refused, so a browser cannot send one.

The state of a channel is *not authenticated* until `helper` has sent `AUTH_RESULT` with result ok, and *authenticated* afterwards. The state is that of the receiver of the message at the time it arrives.

## Message types

| Type | Name | Direction | Not authenticated | Authenticated |
|---|---|---|---|---|
| 0x01 | AUTH | `PageToHelper`, `NetToHelper` | allowed | refused |
| 0x02 | TOUCH | `PageToHelper`, `NetToHelper` | refused | allowed |
| 0x03 | KEY | `PageToHelper`, `NetToHelper` | refused | allowed |
| 0x04 | TEXT | `PageToHelper`, `NetToHelper` | refused | allowed |
| 0x05 | FRAME_ACK | `PageToHelper`, `NetToHelper` | refused | allowed |
| 0x06 | STREAM_SETTINGS | `PageToHelper`, `NetToHelper` | refused | allowed |
| 0x07 | TEXT_RESET | `PageToHelper`, `NetToHelper` | refused | allowed |
| 0x08 | ORIENTATION | `PageToHelper`, `NetToHelper` | refused | allowed |
| 0x09 | STATUS_REQUEST | `PageToHelper`, `NetToHelper` | refused | allowed |
| 0x81 | AUTH_RESULT | `HelperToPage`, `HelperToNet` | allowed | refused |
| 0x82 | FRAME | `HelperToPage`, `HelperToNet` | refused | allowed |
| 0x83 | TEXT_MODE | `HelperToPage`, `HelperToNet` | refused | allowed |
| 0x84 | TEXT_REJECTED | `HelperToPage`, `HelperToNet` | refused | allowed |
| 0x85 | BYE | `HelperToPage`, `HelperToNet` | allowed | allowed |
| 0x86 | STATUS | `HelperToPage`, `HelperToNet` | refused | allowed |
| 0xC1 | CLIENT_CONNECTED | `NetToHelper` only | allowed | refused |
| 0xC2 | CLIENT_GONE | `NetToHelper` only | allowed | allowed |
| 0xC3 | CLOSE | `HelperToNet` only | allowed | allowed |

A type that is not in the table is unknown and refused in every direction. A repeated `AUTH` after a failed attempt is allowed by the codec; whether the connection stays open is decided by `helper`.

## Layouts

Offsets count from the type byte (offset 0).

### AUTH (0x01)

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | protocol version, currently 1 |
| 2 | 1 | password length, 0 to 32 |
| 3 | n | password as typed, raw bytes |

Any version value is decodable so that `helper` can answer with result 4; the layout above does not change between versions. The password is not interpreted by the codec.

### TOUCH (0x02), 7 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | contact, 0 to 10 |
| 2 | 1 | phase: 0 down, 1 move, 2 up, 3 cancel |
| 3 | 2 | x, 0 to 65535 across the picture as sent |
| 5 | 2 | y, 0 to 65535 across the picture as sent |

One message carries one contact. Cancel releases the contact like up. `helper` handles the screen orientation. All contacts and keys are released when the client goes away. The mouse wheel has no message: the page turns it into touch contacts (scroll; Ctrl and wheel: pinch).

### KEY (0x03), 4 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | key, from the list below |
| 2 | 1 | action: 0 down, 1 up |
| 3 | 1 | modifiers: bit 0 Shift, bit 1 Ctrl, bit 2 Alt, other bits zero |

| Key | Value | Key | Value |
|---|---|---|---|
| Enter | 1 | Up | 8 |
| Backspace | 2 | Down | 9 |
| Delete | 3 | Home | 10 |
| Tab | 4 | End | 11 |
| Escape | 5 | PageUp | 12 |
| Left | 6 | PageDown | 13 |
| Right | 7 | | |

There are no raw key codes. Value 0 and values above 13 are refused. Backspace with Ctrl and Alt down, whether from its own modifiers or from those of another held key, is a valid message that `helper` does not inject, because the compositor restarts on that combination.

### TEXT (0x04)

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 2 | length n in bytes, 1 to 4096 |
| 3 | n | UTF-8 text |

The text must be well formed UTF-8: no overlong forms, no surrogates, nothing above U+10FFFF. C0 control characters (U+0000 to U+001F), DEL (U+007F) and C1 control characters (U+0080 to U+009F) are refused; line breaks and tabs are sent as KEY.

### FRAME_ACK (0x05), 5 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 4 | frame number being acknowledged |

### STREAM_SETTINGS (0x06), 2 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | scale in percent: 100 or 50 |

### TEXT_RESET (0x07), 1 byte

The type byte only. The user asks to try the clipboard again after a refused paste; `helper` answers with one `TEXT_MODE`. A forced ASCII setting stays.

### ORIENTATION (0x08), 2 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | orientation: 0 the phone's own setting, 1 portrait, 2 landscape |

`helper` sets the orientation lock of the phone and puts the previous value back on 0 and at the end of the session. Nothing is answered. The pictures keep their size; in landscape their content is turned.

### STATUS_REQUEST (0x09), 2 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | 1 send the status, 0 stop |

After 1, `helper` answers with `STATUS` at once and then every 2 s until 0 or the end of the session. A reading is made at most once in 2 s, however often the value changes. The message counts as an input message.

### AUTH_RESULT (0x81)

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | result: 0 ok, 1 wrong password, 2 rate limited, 3 busy, 4 unsupported version |
| 2 | 2 | seconds to wait, 1 to 65535; present only when the result is 2 |

The message is 2 bytes long, except for result 2 where it is 4 bytes long.

### FRAME (0x82)

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 4 | frame number |
| 5 | 2 | width in pixels, at least 1 |
| 7 | 2 | height in pixels, at least 1 |
| 9 | n | JPEG data, to the end of the message |

The JPEG data must be at least 4 bytes, start with the marker bytes FF D8 FF and end with FF D9. The codec checks nothing else of the image. The next frame is sent only after the acknowledgement of this one; a frame is sent only when the screen changed.

### TEXT_MODE (0x83), 3 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | mode: 0 unicode, 1 ascii |
| 2 | 1 | reason: 0 none (mode unicode only), 1 setting, 2 paste refused (mode ascii only) |

In ascii mode a text is typed in its ASCII form: Latin letters lose their diacritics, `ß`, `æ` and `œ` are spelled out, typographic quotes, dashes, the ellipsis and the no-break space become ASCII signs. Every other character outside ASCII is left out; `TEXT_REJECTED` reports their number. The full table is in [architecture.md](architecture.md).

### TEXT_REJECTED (0x84), 3 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 2 | number of characters not typed, 1 to 4096 |

### BYE (0x85), 2 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | reason: 0 stopped on the phone, 1 protocol error, 2 shutting down |

### STATUS (0x86), 34 bytes

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 4 | user data file system: MiB free |
| 5 | 4 | user data file system: MiB total |
| 9 | 4 | system file system: MiB free |
| 13 | 4 | system file system: MiB total |
| 17 | 4 | memory: MiB used (total minus available) |
| 21 | 4 | memory: MiB total |
| 25 | 1 | processor load in percent |
| 26 | 1 | battery level in percent |
| 27 | 1 | 0 discharging, 1 charging, 2 full, 3 not charging |
| 28 | 1 | Wi-Fi: 0 down, 1 up |
| 29 | 1 | USB network: 0 down, 1 up |
| 30 | 1 | mobile data: 0 down, 1 up |
| 31 | 1 | other network: 0 down, 1 up |
| 32 | 1 | Wi-Fi signal, 0 to 100 |
| 33 | 1 | link that carries the page: 0 unknown, 1 Wi-Fi, 2 USB, 3 mobile, 4 other |

An unknown value is FF in one byte, FFFFFFFF in four bytes; a kind of network the phone does not have is unknown. A free or used size is never above its total. The message has no text field.

### CLIENT_CONNECTED (0xC1)

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | flags: bit 0 reserved, not set by `net`; other bits zero |
| 2 | 1 | peer address length n, 1 to 46 |
| 3 | n | peer address as text |

The peer address is the text form of an IPv4 address (four decimal parts without leading zeros) or of an IPv6 address (groups of one to four hexadecimal digits, at most one `::`, an IPv4 tail allowed). Any other content is refused, so that the address can be logged safely.

### CLIENT_GONE (0xC2) and CLOSE (0xC3), 1 byte

The type byte only. CLIENT_GONE tells `helper` that the page channel ended; all contacts and keys are released. CLOSE tells `net` to close the page channel. `helper` sends CLOSE after every AUTH_RESULT other than ok, and `net` passes on the next login attempt only after that CLOSE.

## Link records

A record is a `u32` length L followed by L bytes, the message. L must be at least 1 and at most the size limit of the direction and state (below). The length is checked as soon as its four bytes are complete, before any byte of the message is stored. A record that violates this is an error of the link: the receiver closes it. Records may arrive split at any position and several records may arrive together.

## Limits

| Limit | Value |
|---|---|
| Message before authentication (receiving `helper`, only AUTH and link-only types) | 64 bytes |
| Message from the page after authentication | 8192 bytes |
| Message from `helper` to the page | 2097152 bytes |
| Password | 32 bytes |
| Text | 4096 bytes |
| Peer address | 46 bytes |
| Time to authenticate | 10 s |
| Input messages | 2000 per second |

The time and rate limits are constants only; enforcing them is up to `helper`. The size limit applies to the whole message, type byte included, and on the link to the record length.

## Error behaviour

A receiver decodes a message with its direction and state. The first matching rule gives the result:

| Order | Result | Condition |
|---|---|---|
| 1 | empty | no byte |
| 2 | too large | longer than the limit of the direction and state |
| 3 | unknown type | type not in the table |
| 4 | wrong direction | type not used in this direction, including link-only types from a browser |
| 5 | wrong state | type not allowed in the current state, including input before authentication |
| 6 | out of range | a length or value outside the layout, checked before the length against the data |
| 7 | truncated | fewer bytes than the layout needs |
| 8 | trailing bytes | more bytes than the layout needs |
| 9 | bad UTF-8 | text that is not well formed or contains a control character |
| 10 | bad image | frame data that is not delimited as a JPEG |

Any refused message is a protocol error: the receiver ends the connection, and `helper` sends BYE with reason 1 when the page channel is still open. A refused message is never partly applied. Nothing is allocated from a length announced by the sender before it passed the limit.

## Test vectors

`tests/protocol/vectors.txt` has one case per line: name, direction and state, message as hexadecimal digits (`-` for no bytes), expected result. Lines starting with `#` are comments. The direction and state is one of `p2h-pre`, `p2h-auth`, `h2p-pre`, `h2p-auth`, `n2h-pre`, `n2h-auth`, `h2n-pre`, `h2n-auth`. The result is `ok:<NAME>` or `error:<name>` with the names of the table above (`empty`, `too-large`, `unknown-type`, `wrong-direction`, `wrong-state`, `out-of-range`, `truncated`, `trailing-bytes`, `bad-utf8`, `bad-image`).
