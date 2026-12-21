# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-PROC-001: code shared by the programs; no Qt, so it is testable on any target.
TEMPLATE = lib
CONFIG += staticlib
CONFIG -= qt
TARGET = flyingfishcore
include(../common.pri)
# REQ-SEC-006: no exceptions in the code that parses hostile input.
QMAKE_CXXFLAGS += -fno-exceptions
HEADERS += version.h protocol.h protocol_limits.h record.h eventlog.h pacing.h screen.h inputstate.h layoutoverride.h textlogic.h netaddress.h http.h websocket.h session.h auth.h controllogic.h service.h appview.h status.h orientation.h
SOURCES += version.cpp protocol.cpp record.cpp eventlog.cpp pacing.cpp screen.cpp inputstate.cpp layoutoverride.cpp textlogic.cpp netaddress.cpp http.cpp websocket.cpp session.cpp auth.cpp controllogic.cpp service.cpp appview.cpp status.cpp orientation.cpp
