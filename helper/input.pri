# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-FUNC-002: touch and key injection.
INCLUDEPATH += $$PWD
HEADERS += $$PWD/input.h $$PWD/dconfsettings.h
SOURCES += $$PWD/input.cpp $$PWD/dconfsettings.cpp
# The layout settings are reached through the system's settings library.
CONFIG += link_pkgconfig
PKGCONFIG += dconf
