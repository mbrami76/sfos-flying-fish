# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-COMP-001: the page served to the PC browser.
TEMPLATE = aux
OTHER_FILES += index.html style.css protocol.js input.js app.js
page.files = index.html style.css protocol.js input.js app.js
page.path = /usr/share/sfos-flying-fish/web
INSTALLS += page
