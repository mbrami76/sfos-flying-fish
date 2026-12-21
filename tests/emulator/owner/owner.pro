# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-003
QT = core dbus
CONFIG += console
TARGET = ff-owner
include($$PWD/../../../common.pri)
SOURCES += main.cpp
