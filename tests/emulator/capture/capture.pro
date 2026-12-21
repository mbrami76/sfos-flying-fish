# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-FUNC-001, REQ-SEC-006: a small program around the capture module for the emulator. It is
# never installed or packaged.
TEMPLATE = app
TARGET = capture-emu
QT = core gui
CONFIG += console
CONFIG -= app_bundle
include(../../../common.pri)
include(../../../helper/capture.pri)
LIBS += -L$$OUT_PWD/../../../core -lflyingfishcore
PRE_TARGETDEPS += $$OUT_PWD/../../../core/libflyingfishcore.a
SOURCES += main.cpp
HEADERS += driver.h
