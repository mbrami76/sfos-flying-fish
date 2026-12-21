# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

Name:       sfos-flying-fish
Summary:    Screen mirroring and control from a PC browser
# The only place that holds the version; common.pri reads it.
Version:    0.1.1
Release:    0.rc1
# The Sailfish OS package lint only accepts this spelling (GPL-3.0-or-later in the source files).
License:    GPLv3+
URL:        https://github.com/mbrami76/sfos-flying-fish
Source0:    %{name}-%{version}.tar.bz2
# Libraries are found by the automatic dependencies; these are loaded at run time or used by the
# scriptlets.
Requires:   sailfishsilica-qt5
Requires:   nemo-qml-plugin-notifications-qt5
# Qt writes the frames as JPEG through a plugin.
Requires:   qt5-plugin-imageformat-jpeg
Requires(pre):    /usr/sbin/useradd
Requires(pre):    /usr/sbin/groupadd
Requires(pre):    /usr/bin/getent
Requires(postun): /usr/sbin/userdel
Requires(postun): /usr/sbin/groupdel
BuildRequires:  pkgconfig(sailfishapp) >= 1.0.2
BuildRequires:  pkgconfig(Qt5Core)
BuildRequires:  pkgconfig(Qt5Gui)
BuildRequires:  pkgconfig(Qt5DBus)
BuildRequires:  pkgconfig(wayland-client)
# Generates the binding of the compositor's recorder protocol.
BuildRequires:  wayland-devel
BuildRequires:  pkgconfig(Qt5Network)
BuildRequires:  pkgconfig(Qt5Quick)
BuildRequires:  pkgconfig(Qt5Qml)
# The test of the application's bus class.
BuildRequires:  pkgconfig(Qt5Test)
# Translations of the application.
BuildRequires:  qt5-qttools-linguist
# TLS and the certificate of the network part.
BuildRequires:  pkgconfig(openssl)
# Keyboard layout settings of the phone.
BuildRequires:  pkgconfig(dconf)

%description
Shows the screen of a Sailfish OS phone in a PC web browser and controls
the phone from there.

# Chum metadata, see Metadata.md in sailfishos-chum/main
%if 0%{?_chum}
Title: Flying Fish
Type: desktop-application
DeveloperName: Michele Brami
Categories:
 - Utility
PackageIcon: https://raw.githubusercontent.com/mbrami76/sfos-flying-fish/main/data/icons/sfos-flying-fish.svg
Screenshots:
 - https://raw.githubusercontent.com/mbrami76/sfos-flying-fish/main/docs/screenshots/stopped.png
 - https://raw.githubusercontent.com/mbrami76/sfos-flying-fish/main/docs/screenshots/running.png
 - https://raw.githubusercontent.com/mbrami76/sfos-flying-fish/main/docs/screenshots/connected.png
 - https://raw.githubusercontent.com/mbrami76/sfos-flying-fish/main/docs/screenshots/browser.png
Custom:
  Repo: https://github.com/mbrami76/sfos-flying-fish
Links:
  Bugtracker: https://github.com/mbrami76/sfos-flying-fish/issues
  Donation: https://liberapay.com/mbrami76
%endif

%prep
%setup -q -n %{name}-%{version}

%build
# No debug packages are made, so the programs are stripped at installation.
%qmake5 QMAKE_STRIP=strip
%make_build

%install
%qmake5_install

# REQ-SEC-006: the account of the network part, without a login, a home of its own or other groups.
# On an upgrade the privileged part is stopped before its files change; the other units follow.
%pre
getent group phonemirror >/dev/null 2>&1 || groupadd -r phonemirror
getent passwd phonemirror >/dev/null 2>&1 || \
    useradd -r -g phonemirror -M -d /var/lib/%{name}-net -s /sbin/nologin phonemirror
if [ "$1" -gt 1 ]; then
    systemctl stop %{name}-helper.service >/dev/null 2>&1 || :
fi

# REQ-SEC-003: nothing is enabled or started; the bus learns the new name by a reload.
%post
systemd-tmpfiles --create /usr/lib/tmpfiles.d/%{name}.conf >/dev/null 2>&1 || :
systemctl daemon-reload >/dev/null 2>&1 || :
systemctl reload dbus >/dev/null 2>&1 || :
# REQ-SEC-006: the device node for input is not changed; a release without the group is reported.
if ! getent group net_bt_admin >/dev/null 2>&1; then
    echo "%{name}: no group net_bt_admin, input from the PC will not work on this release" >&2
    logger -t %{name} "no group net_bt_admin, input will not work" >/dev/null 2>&1 || :
fi

# Removal only.
%preun
if [ "$1" -eq 0 ]; then
    systemctl stop %{name}-helper.service >/dev/null 2>&1 || :
fi

# REQ-SEC-001: the certificate and its key go with the package, and only on removal. The two
# folders are written out, so that no empty macro or variable can widen what is deleted.
%postun
if [ "$1" -eq 0 ]; then
    rm -rf /run/sfos-flying-fish /var/lib/sfos-flying-fish-net
    userdel phonemirror >/dev/null 2>&1 || :
    groupdel phonemirror >/dev/null 2>&1 || :
    systemctl daemon-reload >/dev/null 2>&1 || :
    systemctl reset-failed '%{name}-*' >/dev/null 2>&1 || :
    systemctl reload dbus >/dev/null 2>&1 || :
fi

# Every installed path by name. No file is setuid or has capabilities.
%files
%defattr(0644,root,root,0755)
%attr(0755,root,root) %{_bindir}/%{name}
%dir %{_libexecdir}/%{name}
%attr(0755,root,root) %{_libexecdir}/%{name}/%{name}-helper
%attr(0755,root,root) %{_libexecdir}/%{name}/%{name}-net
%dir %{_datadir}/%{name}
%dir %{_datadir}/%{name}/qml
%{_datadir}/%{name}/qml/CoverPage.qml
%{_datadir}/%{name}/qml/GlanceButton.qml
%{_datadir}/%{name}/qml/GlanceText.qml
%{_datadir}/%{name}/qml/MainPage.qml
%{_datadir}/%{name}/qml/%{name}.qml
%dir %{_datadir}/%{name}/translations
%{_datadir}/%{name}/translations/%{name}-it.qm
%dir %{_datadir}/%{name}/web
%{_datadir}/%{name}/web/app.js
%{_datadir}/%{name}/web/index.html
%{_datadir}/%{name}/web/input.js
%{_datadir}/%{name}/web/protocol.js
%{_datadir}/%{name}/web/style.css
%{_datadir}/applications/%{name}.desktop
%{_sysconfdir}/sailjail/permissions/FlyingFish.permission
%{_datadir}/icons/hicolor/86x86/apps/%{name}.png
%{_datadir}/icons/hicolor/108x108/apps/%{name}.png
%{_datadir}/icons/hicolor/128x128/apps/%{name}.png
%{_datadir}/icons/hicolor/172x172/apps/%{name}.png
%{_datadir}/dbus-1/system.d/it.michelebrami.sfos_flying_fish.conf
%{_datadir}/dbus-1/system-services/it.michelebrami.sfos_flying_fish.service
%{_datadir}/dbus-1/interfaces/it.michelebrami.sfos_flying_fish.xml
/usr/lib/systemd/system/%{name}-helper.service
/usr/lib/systemd/system/%{name}-net.service
/usr/lib/systemd/system/%{name}-net.path
/usr/lib/tmpfiles.d/%{name}.conf

%changelog
* Tue Dec 22 2026 Michele Brami <info@michelebrami.it> - 0.1.1-0.rc1
- Release candidate: the first version released on GitHub.

* Sun Dec 20 2026 Michele Brami <info@michelebrami.it> - 0.1.0-1
- First release.
