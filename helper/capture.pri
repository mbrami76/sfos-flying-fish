# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-FUNC-001: the capture module and what it is built from; shared by the helper and by the
# emulator test program.
include($$PWD/wayland.pri)
INCLUDEPATH += $$PWD
HEADERS += $$PWD/capture.h $$PWD/jpegencode.h
SOURCES += $$PWD/capture.cpp $$PWD/jpegencode.cpp
