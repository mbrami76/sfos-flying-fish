# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

CONFIG += c++11 warn_on
QMAKE_CXXFLAGS += -Wextra -fPIE
QMAKE_CFLAGS += -fPIE
# Test programs are never installed into the package.
CONFIG += no_testcase_installs
# The version is written once, in the spec.
FF_VERSION = $$system(sed -n -e \"s/^Version: *//p;T;q\" $$PWD/rpm/sfos-flying-fish.spec)
DEFINES += FF_VERSION=\\\"$$FF_VERSION\\\"
INCLUDEPATH += $$PWD/core
