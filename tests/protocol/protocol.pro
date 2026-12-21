# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-FUNC-002, REQ-SEC-002, REQ-SEC-006
TARGET = tst_protocol
include(../tests.pri)
SOURCES += tst_protocol.cpp
OTHER_FILES += vectors.txt
DEFINES += VECTORS_FILE=\\\"$$PWD/vectors.txt\\\"
