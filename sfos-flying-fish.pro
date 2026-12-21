# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

TEMPLATE = subdirs
SUBDIRS = core helper net web data rpm tests
# The Silica application needs libraries that the host test build leaves out.
!hostbuild: SUBDIRS += app
helper.depends = core
net.depends = core
app.depends = core
tests.depends = core
