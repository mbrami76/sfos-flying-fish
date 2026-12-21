# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# One test program per module.
TEMPLATE = subdirs
SUBDIRS += version protocol pacing input layout text net control service appview client status
# Programs that need the emulator are built only on request and never installed.
emutests: SUBDIRS += emulator
