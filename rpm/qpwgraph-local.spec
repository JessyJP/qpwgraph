# Native Fedora/openSUSE package for a locally generated source snapshot.
Name: qpwgraph
Version: %{local_version}
Release: %{local_release}%{?dist}
Summary: A PipeWire Graph Qt GUI Interface
License: GPL-2.0-or-later
URL: https://gitlab.freedesktop.org/rncbc/qpwgraph
Source0: %{name}-%{version}.tar.gz
BuildRequires: gcc-c++
BuildRequires: cmake >= 3.15
BuildRequires: make
BuildRequires: pkgconfig
BuildRequires: pkgconfig(Qt6Core)
BuildRequires: pkgconfig(Qt6Gui)
BuildRequires: pkgconfig(Qt6Widgets)
BuildRequires: pkgconfig(Qt6Xml)
BuildRequires: pkgconfig(Qt6Svg)
BuildRequires: pkgconfig(Qt6Network)
BuildRequires: pkgconfig(alsa)
BuildRequires: pkgconfig(libpipewire-0.3)
%if 0%{?suse_version}
Requires: libQt6Gui6
Requires: libQt6Svg6
%else
Requires: qt6-qtbase-gui
Requires: qt6-qtsvg
%endif

%description
qpwgraph manages PipeWire graphs using Qt, with local toolbar and organized
layout enhancements.

%prep
%setup -q

%build
cmake -S . -B build-package -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_BUILD_TYPE=Release -DCONFIG_QT6=ON -DCONFIG_ALSA_MIDI=ON -DBUILD_TESTING=ON
cmake --build build-package %{?_smp_mflags}

%check
QT_QPA_PLATFORM=offscreen ctest --test-dir build-package --output-on-failure

%install
DESTDIR=%{buildroot} cmake --install build-package

%files
%license LICENSE.md
%doc README.md ChangeLog
%{_bindir}/qpwgraph
%{_datadir}/applications/org.rncbc.qpwgraph.desktop
%{_datadir}/icons/hicolor/*/apps/org.rncbc.qpwgraph.*
%{_datadir}/icons/hicolor/*/mimetypes/org.rncbc.qpwgraph.*
%{_datadir}/metainfo/org.rncbc.qpwgraph.metainfo.xml
%{_datadir}/mime/packages/org.rncbc.qpwgraph.xml
%{_mandir}/man1/qpwgraph.1*
