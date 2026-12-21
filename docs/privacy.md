# Privacy

## Stored on the phone

- The certificate of the network part and its key, in `/var/lib/sfos-flying-fish-net`, made at the first start and kept until the package is removed. The fingerprint is stored beside them, in a folder the other parts may read.
- One setting of the application: whether accented letters are typed as plain letters (`/apps/sfos-flying-fish/force-ascii`).
- While the keyboard layout of the phone is switched for typing, the earlier layout values are kept under `/apps/sfos-flying-fish/saved-layout/` and restored afterwards.
- While the PC holds the phone in portrait or landscape, the earlier orientation setting is kept under `/apps/sfos-flying-fish/saved-orientation/` and restored afterwards.
- The password of a run is held in memory only and is new at every start.

Nothing else is written: pictures, typed text, the clipboard and passwords are not logged or saved.

## What leaves the phone

The mirrored picture and the input travel between the phone and the one connected browser, encrypted, and nowhere else. While the overview panel of the page is open, the phone also sends that page, every 2 s: free and total storage, memory in use and total, processor load, battery level and charging state, which kinds of network are up, the Wi-Fi signal and the kind of link in use. These are numbers and fixed codes; no network name, address, account, process or file name is sent, and nothing of it is stored. Another computer on the network can see that a connection exists, between which addresses, when, and how much is sent; see [SECURITY.md](../SECURITY.md).

## Telemetry and external requests

- No usage data, crash reports or identifiers are collected or sent.
- The page makes no request to any other address. It is served from the phone and uses no external script, font, picture or style sheet; the only absolute address in `web/` is the secure WebSocket address built from the host the page was loaded from. The server also sends a content security policy that allows loading from the phone only. The test `tests/web/test_no_external_urls.py` fails when a file of `web/` names another address.
- The clipboard of the phone is used only to paste typed text, and its earlier content is not kept.

## Removing everything

`devel-su pkcon remove sfos-flying-fish` removes the programs, the certificate and its key, the account `phonemirror` and the folders. The settings of the application in dconf can be deleted with `dconf reset -f /apps/sfos-flying-fish/`, run as the device user.
