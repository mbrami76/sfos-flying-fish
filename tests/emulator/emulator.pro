# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-FUNC-001, REQ-FUNC-002: programs that need the emulator; built only with CONFIG+=emutests.
TEMPLATE = subdirs
SUBDIRS = capture input text net owner touch
