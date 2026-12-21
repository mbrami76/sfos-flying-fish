# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-PROC-001, REQ-SEC-003, REQ-SEC-006
TEMPLATE = aux
OTHER_FILES += sfos-flying-fish.desktop
desktop.files = sfos-flying-fish.desktop
desktop.path = /usr/share/applications
INSTALLS += desktop
permission.files = FlyingFish.permission
permission.path = /etc/sailjail/permissions
INSTALLS += permission

buspolicy.files = it.michelebrami.sfos_flying_fish.conf
buspolicy.path = /usr/share/dbus-1/system.d
activation.files = it.michelebrami.sfos_flying_fish.service
activation.path = /usr/share/dbus-1/system-services
interface.files = it.michelebrami.sfos_flying_fish.xml
interface.path = /usr/share/dbus-1/interfaces
units.files = sfos-flying-fish-helper.service sfos-flying-fish-net.service sfos-flying-fish-net.path
units.path = /usr/lib/systemd/system
INSTALLS += buspolicy activation interface units

# tmpfiles.d wants the name to end in .conf.
tmpfiles.path = /usr/lib/tmpfiles.d
tmpfiles.extra = install -D -m 644 $$PWD/sfos-flying-fish.tmpfiles $(INSTALL_ROOT)$$tmpfiles.path/sfos-flying-fish.conf
INSTALLS += tmpfiles

# The icon the desktop file names, in the sizes of the launcher; made from icons/sfos-flying-fish.svg.
for(size, $$list(86 108 128 172)) {
    name = icon$$size
    $${name}.files = icons/$${size}x$${size}/sfos-flying-fish.png
    $${name}.path = /usr/share/icons/hicolor/$${size}x$${size}/apps
    INSTALLS += $$name
}
OTHER_FILES += icons/sfos-flying-fish.svg
