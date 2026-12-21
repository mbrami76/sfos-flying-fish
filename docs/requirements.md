# Requirements

Impact: critical (fixed), major, minor. The requirements are implemented and tested with the emulator; the tests on the phone are open.

| ID | Requirement | Impact |
|---|---|---|
| REQ-FUNC-001 | The phone screen is shown live on a PC. | critical |
| REQ-FUNC-002 | The PC has full control of the phone: touch gestures (including edge swipes) and keyboard text input. Fields that refuse paste accept ASCII only. | critical |
| REQ-FUNC-003 | When non-ASCII text cannot be entered, the application detects it and switches to ASCII input automatically. A setting can force ASCII input. | major |
| REQ-FUNC-004 | The PC can set the phone's screen to portrait or landscape; the phone's own setting returns when the session ends. | minor |
| REQ-FUNC-005 | The page can show the storage, memory, processor load, battery and network state of the phone, while the panel for them is open. | minor |
| REQ-COMP-001 | The PC side needs only a web browser, served by the phone; nothing is installed on the PC. | major |
| REQ-COMP-002 | Windows and Linux PCs are supported. macOS is out of scope. | major |
| REQ-COMP-003 | The target device is the Jolla Phone 2026 on the current Sailfish OS release. | critical |
| REQ-CONN-001 | The connection works over Wi-Fi. | critical |
| REQ-CONN-002 | The connection works over USB. | critical |
| REQ-CONN-003 | Screen mirroring may require Developer mode. | minor |
| REQ-SEC-001 | All connections between PC and phone are encrypted; there is no unencrypted fallback. | critical |
| REQ-SEC-002 | Every connection requires a password provided by the phone application. | critical |
| REQ-SEC-003 | The server runs only after it is started on the phone and can be stopped from there at any time. | major |
| REQ-SEC-004 | The phone shows when a PC is connected. | major |
| REQ-SEC-005 | Repeated failed password attempts are rate limited. | major |
| REQ-SEC-006 | Each part of the application runs with only the rights it needs. | major |
| REQ-SEC-007 | The status of the phone carries numbers and fixed codes only, no names or addresses. It is sent only after login, only while the panel is open, and only to the connected page. | major |
| REQ-UX-001 | The mirrored image fits the browser window without scrollbars and without distortion. | major |
| REQ-PROC-001 | The application is released publicly as free software under a licence compatible with its components. | critical |

## Assumptions

| ID | Assumption | Links | Status |
|---|---|---|---|
| ASM-001 | lipstick2vnc (GPL-2.0-or-later) can be built upon. | REQ-FUNC-001, REQ-PROC-001 | failed for the server; capture code reusable |
| ASM-002 | Its input injection is sufficient. | REQ-FUNC-002 | failed |
| ASM-003 | A browser accepts the certificate of the phone with acceptable effort. | REQ-COMP-001, REQ-SEC-001 | verified: Chromium and Firefox on Linux, Edge on Windows; Firefox on Windows not tested |
| ASM-004 | A browser viewer performs adequately. | REQ-COMP-001 | verified over USB; Wi-Fi is slower |
| ASM-005 | Capture and input rights can be obtained with an installed package. | REQ-FUNC-001, REQ-FUNC-002 | verified without root, also from the installed package (emulator) |
| ASM-006 | Authentication has to happen inside TLS. | REQ-SEC-002 | verified |
| ASM-007 | A privileged program can inject multi-touch gestures. | REQ-FUNC-002 | verified |
| ASM-008 | Text of any script can be entered in the focused field. | REQ-FUNC-002 | verified in the Notes application; some fields refuse paste |
| ASM-009 | The application can detect that pasted text was not taken. | REQ-FUNC-003 | verified with limits: one refusing field tested |
