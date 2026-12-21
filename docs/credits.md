# Credits and licences

The combined work is distributed under GPL-3.0-or-later, see [LICENSE](../LICENSE). Every file of this project carries the same identifier and a copyright line.

## Code and files taken over

| Component | Licence | Use |
|---|---|---|
| Lipstick2vnc | GPL-2.0-or-later | The way the compositor's recorder protocol is used (binding, set-up, frame events, shared-memory buffers, upside-down frames) follows this program. The notice stays in `helper/capture.cpp`. |
| Compositor recorder protocol file (`helper/protocol/lipstick-recorder.xml`) | Permissive licence of its copyright holder, in the file | Describes the interface of the compositor; the code that talks to it is generated from it. The notice stays in the file. |

## Libraries used

| Library | Licence | Use |
|---|---|---|
| Qt 5 | LGPL-3.0 and others, per module | Application, network and test code, and the picture encoder (JPEG plugin). Linked dynamically from the system. |
| OpenSSL | Apache-2.0 | TLS and the certificate of the network part. Linked dynamically from the system. |
| libdconf | LGPL-2.1-or-later | The setting of the application and the keyboard layout setting of the phone. Linked dynamically from the system. |
| Wayland client library | MIT | Connection to the compositor. Linked dynamically from the system. |

No library is shipped in the package.

## Why the licences fit together

- GPL-2.0-or-later code may be used under version 3: the "or later" lets the combined work use GPL-3.0-or-later.
- The permissive licence of the protocol file allows use, copying and distribution when the notice stays, which it does; it places no limit on the licence of the combined work.
- LGPL and MIT libraries are used through their public interfaces and linked dynamically, so the combined work is not bound by their terms beyond the usual notices.
- Apache-2.0 is compatible with GPL-3.0, and the libraries are linked dynamically from the system image of the phone.

The platform libraries are those of the Sailfish OS image, not part of this repository.
