# Linux packages

Each distro gets one package, `noobwarrior` (`noobwarrior-git` on Arch). It has the CLI/server (`noobwarrior`), the Qt app (`noobwarrior-gui`), the plugins, a desktop entry, systemd system and user units, and the `noobwarrior` service account. Once it's installed, `sudo systemctl enable --now noobwarrior` starts the server, which keeps its data in `/var/lib/noobwarrior`.

The program files go in `/opt/noobwarrior`. `/usr/bin/noobwarrior` and `/usr/bin/noobwarrior-gui` are small wrappers that exec them by full path, because the app finds its plugins relative to `argv[0]`. The units, desktop entry and sysusers file go where the system expects them.

The Windows-only `noobhook_*` DLL and injector aren't built here. To launch engines, copy them into `/opt/noobwarrior` yourself.

## Arch

```sh
cd Ports/Arch && makepkg -si
```

Builds `noobwarrior-git` from the latest GitHub master. The build downloads the Git LFS files and the CPM dependencies, so it needs network access.

## Debian / Ubuntu

```sh
sudo apt install build-essential devscripts debhelper cmake ninja-build pkgconf git git-lfs \
    libssl-dev libglib2.0-dev libsecret-1-dev libssh2-1-dev libbz2-dev liblzma-dev libgl-dev \
    qt6-base-dev qt6-multimedia-dev qt6-svg-dev
Ports/Debian/build.sh
```

Needs GCC 14 or newer (Debian 13, Ubuntu 24.10+). The `.deb` ends up in `Ports/dist/`.

## Fedora / RHEL

```sh
sudo dnf install rpm-build systemd-rpm-macros cmake ninja-build gcc-c++ libstdc++-static git git-lfs \
    openssl-devel glib2-devel libsecret-devel libssh2-devel bzip2-devel xz-devel libglvnd-devel \
    qt6-qtbase-devel qt6-qtmultimedia-devel qt6-qtsvg-devel
Ports/RedHat/build.sh
```

The spec asks for GCC 14, so on RHEL/Alma/Rocky you'd have to adjust it to use `gcc-toolset-14`. The `.rpm` ends up in `Ports/dist/`.

## Source tarball

`Common/make-source-tarball.sh` packs the checkout (uncommitted changes included) with the LFS files and a pre-filled `.cache/cpm`. That lets the Debian and RPM builds run with no network, the way sbuild/pbuilder/mock expect. Both `build.sh` scripts make one if you don't pass one in. You can also hand the tarball to one of those tools yourself.

## Shared files

`Common/` holds what all three formats share: `install.sh`, which stages a build into a package root, the CMake flags in `cmake-options.txt`, and the unit, sysusers and desktop files.

`.github/workflows/packages.yml` builds all three packages in CI and uploads them as run artifacts.
