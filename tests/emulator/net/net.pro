# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-002, REQ-SEC-005, REQ-SEC-006: a stand-in for the privileged part, to test the network
# part. It is never installed or packaged.
TEMPLATE = app
TARGET = fake-helper
CONFIG += console
CONFIG -= qt app_bundle
include(../../../common.pri)
LIBS += -L$$OUT_PWD/../../../core -lflyingfishcore
PRE_TARGETDEPS += $$OUT_PWD/../../../core/libflyingfishcore.a
SOURCES += fakehelper.cpp
OTHER_FILES += test_net.py
