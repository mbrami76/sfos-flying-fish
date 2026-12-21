# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

CONFIG += testcase
CONFIG -= qt
include($$PWD/../common.pri)
LIBS += -L$$OUT_PWD/../../core -lflyingfishcore
PRE_TARGETDEPS += $$OUT_PWD/../../core/libflyingfishcore.a
