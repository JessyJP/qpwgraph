# qpwgraph - A PipeWire Graph Qt GUI Interface

![Screenshot](src/images/qpwgraph_screenshot-5.png)

  **qpwgraph** is a graph manager dedicated to [PipeWire](https://pipewire.org),
  using the [Qt C++ framework](https://qt.io), based and pretty much like the
  same of [QjackCtl](https://qjackctl.sourceforge.io).

  Source code repository: https://gitlab.freedesktop.org/rncbc/qpwgraph

  Upstream author: Rui Nuno Capela <rncbc@rncbc.org>.

## Prerequisites

  **qpwgraph** software prerequisites for building are a C++20 compiler
  (_g++_), the [Qt C++ framework](https://qt.io) (_qt6-qtbase-devel_ or
  _qt5-qtbase-devel_) and of course the [PipeWire API](https://pipewire.org)
  C development libraries and headers (_pipewire-devel_).

  Optionally on build configure time, [ALSA](https://www.alsa-project.org)
  development libraries and headers (_alsa-devel_) are also required if
  ALSA MIDI (Sequencer) support is desired (`cmake -DCONFIG_ALSA_MIDI=[1|ON]`...).

## Building

  **qpwgraph** uses the [CMake](https://cmake.org) build system, version
  3.15 or newer.

  On the source distribution top directory:

    cmake [-DCMAKE_INSTALL_PREFIX=<prefix>] -B build
    cmake --build build [--parallel <Njobs>]

  After successful build you may test run it immediately as follows:

    build/src/qpwgraph

  If you may install it permanently, then run, optionally as root:

    [sudo] cmake --install build

  Note that the default installation path (\<_prefix_\>) is `/usr/local` .


  Enjoy.

## Documentation

  * [User Manual](docs/qpwgraph-user_manual.md)
  * [How To Use The Patchbay](docs/qpwgraph_patchbay-user_manual.md)

## License

  **qpwgraph** is free, open-source software, distributed under the terms of
  the GNU General Public License ([GPL](https://www.gnu.org/copyleft/gpl.html))
  version 2 or later.

## Copyright

  Copyright (C) 2021-2026, rncbc aka Rui Nuno Capela. All rights reserved.


## Local UI changes

The primary toolbar separates connection, history, organization, and zoom actions
with visible dividers. Buttons use larger icons and padding.

- **Arrange** (`Ctrl+R`) tidies the whole graph, or just the selected nodes, once.
  Afterwards nodes can be moved freely and stay where they are put. Each Arrange
  is a single undo step.
- Its dropdown, also under **View / Arrange Layout**, picks the layout and runs it:
  - **Chains** (default): sources on the left, destinations on the right, and each
    chain of processing nodes in its own coloured island, with as few crossings
    and as many level wires as possible. Unconnected nodes go below, by type. The
    same connections always give the same picture.
  - **Stages**: a band for each media type (MIDI, audio + MIDI, audio, video,
    other), split into sources, processing and destinations, with idle nodes right
    below. Shows what each node is rather than what it is connected to.
  - **Signal flow**: the Sugiyama layout.
  - **Compact**: the topological sort.
- Islands follow their nodes. A node dropped out in the open leaves its island, and
  one dropped onto another island joins it.
- While there are islands, new nodes go to a free spot in the matching one without
  moving anything else. Connecting or disconnecting never moves nodes.
- **Shift + click** selects all ports from the last clicked one, on the same node.
- **Ctrl or Shift + drag** from a selected port drags a wire for every selected port, in
  parallel, and links them in order to consecutive ports.
- **Fit All** includes visible islands. **100%** restores actual-size text.
- Node and port labels display their complete names, with a minimum 11-point font.

The layout, islands, and node positions survive restarts. Arranging only changes
visual placement; it does not create or remove routing links.

The design is described in [docs/arrange-chains-spec.md](docs/arrange-chains-spec.md).

Layout checks:

```sh
make test
make test DIST=debug
```

## Local development with Make

The root Makefile wraps CMake, so Make and an IDE use the same source and build
configuration. Release is the default; debug and release have separate builds.

```sh
make                         # configure and build release
make run                     # build and launch release
make run DIST=debug          # build and launch debug
make test                    # build release and run the layout tests
make test DIST=debug
make configure               # explicitly refresh CMake configuration
make clean                   # remove only the release build
make clean DIST=debug        # remove only the debug build
make reset-settings          # back up and reset the isolated settings
make help
```

`make help` displays monochrome command icons and terminal colours. Redirected output stays
free of colour codes; set `NO_COLOR=1` to disable colours in a terminal too.

Generated files stay inside the Git-ignored `local-test/` directory:

- `build/release/` and `build/debug/` contain the CMake build trees.
- `config/` stores settings shared by both configurations.
- `backups/` stores settings saved by `make reset-settings`.

`make run` uses those isolated settings and connects to `pipewire-0`, with automatic
patchbay routing initially disabled. Close the local app before resetting settings.
`make clean` preserves settings, backups, and the other build configuration.
Existing baseline builds and backups are also preserved.

Use `JOBS=8` to change build parallelism, `PW_REMOTE=...` to choose the PipeWire
service, `CMAKE_ARGS="..."` for extra CMake options, and `ARGS="..."` for app arguments.
The IDE can open this repository as a CMake project or use either Make build tree.

## Native Linux packages

Package the current working tree, including uncommitted source additions:

```sh
make pack                    # detect the native distribution
make pack DIST=deb           # same as make pack-deb
make pack DIST=rpm           # same as make pack-rpm
make pack DIST=arch          # same as make pack-arch
make pack-deb             # Debian / Ubuntu
make pack-rpm             # Fedora / openSUSE
make pack-arch            # Arch / Arch derivatives, including Omarchy
make install                 # build, then install using the native package manager
make isntall                 # alias for make install
make pack PACKAGE_RELEASE=2 JOBS=8
```

`pack-deb`, `pack-rpm`, and `pack-arch` are shortcuts for `pack DIST=...`.
The earlier `package` and `package-*` spellings remain compatibility aliases.
`make install` also accepts `DIST=auto|deb|rpm|arch`; its default is the native
system. Build/run commands retain `DIST=release|debug`. Packaging also accepts
those build flavours for compatibility and always produces a Release package.

Each format must be built on its native distribution; there is no container build
or binary conversion. Packages always use a separate Release build with Qt6 and
ALSA MIDI enabled, even when `DIST=debug`. `CMAKE_ARGS` applies to development
builds only. Python 3, Git, CMake, a C++20 compiler and pkg-config are required.

Install packaging/build dependencies first:

- Debian/Ubuntu: `sudo apt install debhelper dpkg-dev fakeroot cmake g++ pkg-config qt6-base-dev qt6-svg-dev libasound2-dev libpipewire-0.3-dev`.
- Fedora: `sudo dnf install rpm-build gcc-c++ make cmake pkgconf-pkg-config qt6-qtbase-devel qt6-qtsvg-devel alsa-lib-devel pipewire-devel`.
- openSUSE: `sudo zypper install rpm-build gcc-c++ make cmake pkg-config qt6-base-devel qt6-svg-devel alsa-devel pipewire-devel`.
- Arch: `sudo pacman -S --needed base-devel cmake git python qt6-base qt6-svg alsa-lib libpipewire`.

Builds run as your normal user and run the application tests before packaging.
Missing build dependencies cause an error; the build never installs them itself.
The Arch recipe is a template populated with the local source version and checksum
by the packaging command; use `make pack-arch` rather than running it directly.

Finished, unsigned packages are in `local-test/packages/<deb|rpm|arch>/`.
Intermediate source snapshots and native build files stay under
`local-test/packaging/<format>/`. These directories are ignored by Git and preserved
by `make clean`; they can be removed when no package build is running.

Package versions use the numeric CMake project version and a local revision:
Debian `1+local1`, RPM `1.local1`, and Arch `1.1` for this development version.
Debian/RPM preserve a matching upstream revision before adding the local suffix. Increase
`PACKAGE_RELEASE` when upgrading an already installed local build of the same
project version. Packages retain the name `qpwgraph` and install under `/usr`.

`make install` builds a fresh package and passes that exact artifact to
`sudo apt install`, `sudo dnf install` / `sudo zypper install`, or `sudo pacman -U`.
Only installation is elevated, and the package manager retains its confirmation
prompt. Do not run Make with sudo. The command preserves normal user settings,
does not import the isolated test settings, and does not restart the running app.
The new executable is used on the next normal launch.

Debian packaging is build-tested on Debian 13. RPM and Arch recipes require
build/install validation on their matching native distributions.
