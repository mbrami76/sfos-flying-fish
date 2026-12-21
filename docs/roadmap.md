# Roadmap

What is planned, and what is not built and why. Planned items are intentions without dates; each one needs its own requirements and a security review before it is built, because every one of them widens what the program can reach on the phone.

| Item | State | Reason |
|---|---|---|
| Control center on the PC | Not built | The phone is controlled from the web page; a separate program would need an installation on the PC, which the page avoids. |
| H.264 | Not built | Frames are JPEG, which every browser decodes without extra code. A video codec needs an encoder that is not part of the platform. |
| Paired computers by client certificate | Not built, not verified | The password is the only means of access. A client certificate would let a known computer skip it, but whether browsers on both supported systems handle it with acceptable effort was not checked. |
| macOS | Not built | The browsers on this system were not tested, and no device was available. |
| Narrower permissions | Not built | The privileged part needs screen capture, input injection and the clipboard, and the sandbox of the platform does not offer them. The rights are kept apart in two programs instead; see [SECURITY.md](../SECURITY.md). |
| Firefox on Windows | Not verified | Chromium on Linux and Edge on Windows were tested, and a Firefox derivative on Linux for the certificate warning and the page load. |

## Planned

| Item | Content | Note |
|---|---|---|
| Sound | Transmission of the phone's sound to the PC. | Needs a second path through the system, beside the picture. |
| Management page | A page for managing the phone from the PC: a file browser, contacts and calendar, notes and documents, in the manner of a personal information manager. | Reaches the data of other applications and the user's folders, which the program does not touch today; permissions and the sandbox are to be designed first. |
| Video mode | A mode for watching videos and shows, and for pictures at high resolution and high frame rate. | Needs a video path instead of still frames, and with it an encoder that is not part of the platform. |
| Indicator on the phone | A persistent sign on the phone, visible over other applications, that the screen is being mirrored. | Ordinary applications cannot draw above others on this platform; it needs a way into the compositor or the status area, which is to be examined first. |
| Toolbar controls | Buttons on the page for gestures that are hard to make with a mouse: home, close, notifications, top menu, context menu, lock. | The gestures are sent as the touches the page already sends; lock needs one more key on the phone's side. The exact gesture for each action is to be checked on the phone. |
| Actions on notifications | Notifications that can be acted on: actions on the notification of this program (for example ending the connection from it), and the phone's notifications shown on the page with actions on them. | Showing the notifications of other applications on the page passes their content to the PC; it belongs with the management page and needs its own permissions design. |
| Own certificate and host name | An option to use a certificate and key supplied by the user, for a name that the user controls, so that the browser shows no warning. | The default stays the program's own certificate with the fingerprint comparison. The chosen name would be accepted in the Host check beside the addresses, which needs its own review. |
