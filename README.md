# Flying Fish

Screen mirroring for Sailfish OS: the phone screen is shown in a PC web browser and the phone is controlled from there, over Wi-Fi or USB, on an encrypted and password-protected connection.

**Status:** first version, 0.1.0. Tested on the Sailfish OS emulator and on a Jolla Phone 2026 over Wi-Fi and USB. Not yet verified: landscape orientation, browsers other than those listed below over a real network, and some conditions of use. Packages are unsigned and are not in a store.

![Flying Fish on the phone, stopped, with the Start button](docs/screenshots/stopped.png)
![Flying Fish on the phone, running, showing the password, the address and the certificate fingerprint](docs/screenshots/running.png)
![Flying Fish on the phone with a PC connected, and the notification of the connection](docs/screenshots/connected.png)
![The phone screen shown in a PC web browser, with the toolbar above it](docs/screenshots/browser.png)

The screenshots come from the emulator; the password and addresses in them are valid for one run only.

- [Requirements](docs/requirements.md)
- [Architecture](docs/architecture.md)
- [Security](SECURITY.md)
- [Privacy](docs/privacy.md)
- [Roadmap](docs/roadmap.md)
- [Credits and licences](docs/credits.md)
- [Contributing](CONTRIBUTING.md)

## What it does

- Shows the phone screen in a web browser; nothing is installed on the PC.
- Sends mouse, touch, wheel and keyboard input to the phone, including edge swipes and text with accents and other scripts.
- Works over the phone's Wi-Fi and USB network addresses, encrypted, with a new password at every start.
- One PC at a time. No audio, no file transfer.

## Installation

For Sailfish OS 5 with the device user `defaultuser`. The package is not in the store; installing it needs Developer mode.

- **Download:** the packages and `SHA256SUMS` are on the [releases page](https://github.com/mbrami76/sfos-flying-fish/releases). The packages are not signed; the checksum is checked with `sha256sum -c SHA256SUMS`. The `aarch64` package is for phones, the `i486` package for the emulator.
- **Install:** copy the RPM for the processor of the phone (`aarch64`) to the phone and, in the terminal, run `devel-su pkcon install-local <file>.rpm`.
- **Created on the phone:** the programs and their files; a system account `phonemirror` without login for the network part; its certificate in `/var/lib/sfos-flying-fish-net`; the folder `/run/sfos-flying-fish`. Nothing is started at boot.
- **Upgrade:** install the newer package over the old one. The certificate stays.
- **Remove:** `devel-su pkcon remove sfos-flying-fish`. The certificate, the account and the folders are removed with it.

## User guide

### Connect

1. On the phone, open Flying Fish from the launcher, allow the permissions it asks for at the first start, and tap Start. No port is open before that.
2. On the PC, open the `https://` address shown on the phone, typed as shown: the address is a number, and names or forwarded ports are refused: the browser then shows one line saying to use the address shown on the phone.
3. The browser warns about the certificate, which the phone made itself. Compare its SHA-256 fingerprint with the one on the phone, as described in [SECURITY.md](SECURITY.md), and accept it only if they match.
4. Type the password shown on the phone and press Enter. Capitals count the same as small letters, and the hyphens may be left out.

After three wrong passwords each further one adds a waiting time, up to 60 s. After 30 in a row the server stops; it is started again on the phone.

### Control

| On the PC | On the phone |
|---|---|
| click, hold, drag | tap, long press, swipe |
| drag starting in the margin around the picture | edge swipe |
| wheel | scroll |
| Ctrl and wheel | two-finger pinch |
| touches on a PC touch screen | the same touches |
| typing and pasting | text in the focused field |
| Enter, Backspace, Delete, Tab, Escape, arrows, Home, End, Page Up, Page Down | the same keys |

The toolbar has Quality (100 % or 50 %, the lower one for a slow network), Rotate (the view only), Orientation (holds the phone in landscape or portrait until the session ends), Full screen, Phone and Disconnect. Shortcuts that the browser or the PC reserves are not passed on, and Ctrl+Alt+Backspace is never typed on the phone, where it restarts the user interface. "Phone" opens a panel with the phone's free storage, memory in use, processor load, battery and network state; the phone sends these only while the panel is open. While it is open, Escape closes it and is not sent to the phone. Shortcuts that the browser or the PC reserves are not passed on, and Ctrl+Alt+Backspace is never typed on the phone, where it restarts the user interface.

### Text

Plain ASCII is typed as key presses; meanwhile the phone uses the `us` keyboard layout, and the previous one is restored afterwards. Other characters are pasted through the phone's clipboard, whose earlier content is lost. Some fields and applications, Android applications among them, do not take a paste: the page then says "ASCII only (paste refused)" and types key presses instead. "Try clipboard again" returns to pasting. The switch "Type accents as plain letters (ASCII)" on the phone turns pasting off.

The phone types about 60 characters per second; the page sends text and keys no faster, and what the phone still cannot take is refused with a notice. A paste of more than 4096 bytes is refused as a whole, with a notice, and nothing of it is typed.

In both cases Latin letters are typed without their diacritics (é as e, ñ as n), ß as ss, æ and œ as ae and oe, typographic quotes as `'` and `"`, dashes as `-`, the ellipsis as three full stops and the no-break space as a space. Every other character outside ASCII, such as the euro sign, emoji or other scripts, is left out, and the page reports how many.

### Stop

Stop on the phone ends the connection at once. Closing the application on the phone stops the server too; leaving it in the background does not. While the display is off, the page keeps the last picture. A notification on the phone tells when a PC connects and disconnects.

## Supported browsers

| Browser | System | Version | Tested |
|---|---|---|---|
| Chromium | Linux | 156 | all of the above |
| Edge | Windows 11 | 158 | login, picture, mouse, keyboard, paste, connection handling |
| LibreWolf | Linux | 162 | certificate warning and page load only |

The system must be Linux or Windows; macOS is not supported.

## Build

The packages are built with the Sailfish SDK, in an empty folder outside the sources (`<sources>` is the top folder of the sources):

```
mkdir build && cd build
sfdk -c target=SailfishOS-5.1.0.11-aarch64 build-init
sfdk -c target=SailfishOS-5.1.0.11-aarch64 build <sources>
```

`SailfishOS-5.1.0.11-i486` is the target for the emulator; its build uses a folder of its own, and two builds do not run at the same time. The RPM is written to `RPMS/` of the build folder. The version is the one in `rpm/sfos-flying-fish.spec`. Sources taken from a Git clone get the branch and the commit in the package version; a `git archive` export does not.

The host tests need no phone: in a build folder of the i486 target, `sfdk -c target=SailfishOS-5.1.0.11-i486 build-shell qmake <sources>/sfos-flying-fish.pro CONFIG+=hostbuild` followed by the same command with `make` and with `make check` builds and runs every test program. The page is tested with `python3 -B tests/web/test_web.py`, which needs Chromium.

The workflow in `.github/workflows/release.yml` builds both packages in a container, runs the host tests and writes `SHA256SUMS`. It runs on pushes to `main`, on pull requests and on tags that start with `v`.

## Releases

A tag that starts with `v` makes the workflow create a release with both packages and `SHA256SUMS`; a tag with `rc` in it is a pre-release. Versions follow `MAJOR.MINOR.PATCH`.

## Development

The development of this project included generative AI tools.

Translations of the application are welcome, see [Contributing](CONTRIBUTING.md#translations).

## Support

The development can be supported on [Liberapay](https://liberapay.com/mbrami76).

## Licence

GPL-3.0-or-later, see [LICENSE](LICENSE).
