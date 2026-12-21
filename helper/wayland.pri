# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-FUNC-001: the C binding of the compositor's recorder protocol is generated at build
# time from the protocol description, so that the build needs wayland-client and its scanner
# (pkgconfig(wayland-client), wayland-scanner) and no generated file is kept in the tree.
CONFIG += link_pkgconfig
PKGCONFIG += wayland-client
WL_XML = $$PWD/protocol/lipstick-recorder.xml
WL_HEADER = $$OUT_PWD/wayland-lipstick-recorder-client-protocol.h
WL_CODE = $$OUT_PWD/wayland-lipstick-recorder-protocol.c
!system(wayland-scanner client-header $$WL_XML $$WL_HEADER): error("wayland-scanner failed (client-header)")
!system(wayland-scanner private-code $$WL_XML $$WL_CODE): error("wayland-scanner failed (private-code)")
INCLUDEPATH += $$OUT_PWD
SOURCES += $$WL_CODE
