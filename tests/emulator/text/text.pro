# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-006: a small program around the text module for the
# emulator. It is never installed or packaged.
TEMPLATE = app
TARGET = text-emu
QT = core gui
CONFIG += console
CONFIG -= app_bundle
include(../../../common.pri)
include(../../../helper/wayland.pri)
include(../../../helper/input.pri)
include(../../../helper/text.pri)
LIBS += -L$$OUT_PWD/../../../core -lflyingfishcore
PRE_TARGETDEPS += $$OUT_PWD/../../../core/libflyingfishcore.a
SOURCES += main.cpp
HEADERS += driver.h
OTHER_FILES += field.qml
