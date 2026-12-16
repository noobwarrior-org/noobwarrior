# Builds from the tarball made by Ports/Common/make-source-tarball.sh; build.sh fills in the version.
%global nwversion 0.2

%global _lto_cflags %{nil}
%global debug_package %{nil}
%global __brp_check_rpaths %{nil}

Name:           noobwarrior
Version:        %{nwversion}
Release:        1%{?dist}
Summary:        An all-in-one toolkit for everyone's favorite block game
License:        LGPL-3.0-only
URL:            https://github.com/noobWarrior-org/noobWarrior
Source0:        noobwarrior-%{version}.tar.gz
Source1:        noobwarrior.sysusers
ExclusiveArch:  x86_64 aarch64

BuildRequires:  cmake >= 3.22
BuildRequires:  ninja-build
BuildRequires:  gcc-c++ >= 14
BuildRequires:  libstdc++-static
BuildRequires:  git
BuildRequires:  pkgconfig
BuildRequires:  systemd-rpm-macros
BuildRequires:  openssl-devel
BuildRequires:  glib2-devel
BuildRequires:  libsecret-devel
BuildRequires:  libssh2-devel
BuildRequires:  bzip2-devel
BuildRequires:  xz-devel
BuildRequires:  libglvnd-devel
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtmultimedia-devel
BuildRequires:  qt6-qtsvg-devel

%{?sysusers_requires_compat}

%description
An all-in-one toolkit for everyone's favorite block game

%prep
%autosetup -n noobwarrior-%{version}

%build
cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_FLAGS="%{optflags}" \
    -DCMAKE_CXX_FLAGS="%{optflags}" \
    -DCMAKE_EXE_LINKER_FLAGS="%{build_ldflags}" \
    -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
    $(cat Ports/Common/cmake-options.txt)
cmake --build build %{?_smp_mflags}

%install
Ports/Common/install.sh build %{buildroot}
rm -rf %{buildroot}%{_datadir}/licenses

%pre
%sysusers_create_compat %{SOURCE1}

%post
%systemd_post noobwarrior.service
%systemd_user_post noobwarrior.service

%preun
%systemd_preun noobwarrior.service
%systemd_user_preun noobwarrior.service

%postun
%systemd_postun_with_restart noobwarrior.service

%files
%license LICENSE
%dir /opt/noobwarrior
/opt/noobwarrior/noobwarrior
/opt/noobwarrior/databases
/opt/noobwarrior/lang
/opt/noobwarrior/plugins
/opt/noobwarrior/priv-plugins
%{_bindir}/noobwarrior
%{_unitdir}/noobwarrior.service
%{_userunitdir}/noobwarrior.service
%{_sysusersdir}/noobwarrior.conf
/opt/noobwarrior/noobwarrior-gui
%{_bindir}/noobwarrior-gui
%{_datadir}/applications/noobwarrior-gui.desktop
%{_datadir}/pixmaps/noobwarrior.png

%changelog
* Mon Dec 14 2026 noobWarrior Developers <noobwarrior@localhost> - 0.2-1
- Initial package
