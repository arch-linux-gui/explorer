# Explorer - ALG App Store and GUI package management tool

A modern, native package manager for Arch Linux built with Qt6 and C++20. This is a complete rewrite of the original Wails-based application (formerly known as ALG App Store). It is a GUI frontend to libalpm.

## Features

- **Search Packages**: Search through official Arch repositories (core, extra) and AUR
- **View Installed Packages**: Browse and manage installed packages
- **Check for Updates**: View available updates for both official and AUR packages
- **Package Management**: Install, uninstall, and update packages
- **No partial upgrades**: installing a repository package with nothing pending is a plain `pacman -S --needed`. If updates are pending (the installed packages are older than the local package databases), Explorer says so ("Installing <pkg> requires updating the system first", with the number of updates and their download size) and offers **Update and Install**, which runs `pacman -Syu --needed -- <pkg>` as one transaction, or Cancel; installing the package alone would be a partial upgrade, which Arch does not support. **Update** on one repository package of the Updates page always updates the whole system (`pacman -Syu`): if other updates are pending, Explorer first says "Updating <pkg> requires updating the whole system" (with the number of updates and their download size) and offers **Update System** or Cancel. An AUR install whose dependencies include repository packages asks the same way before any PKGBUILD review ("Installing <pkg> needs <n> packages from the repositories, which requires updating the system first"); **Update and Install** runs `pacman -Syu --needed -- <dependencies>` as one transaction, marks only those dependencies as such (`pacman -D --asdeps`), then builds. **Update All** runs `pacman -Syu` before its AUR builds, so it does not ask
- **Conflicting packages**: when packages to install conflict with installed ones (switching NVIDIA driver generations: `nvidia-580xx-utils` conflicts with `nvidia-utils`, `nvidia-580xx-dkms` with `nvidia-open`), the install confirmation lists them under **Will be removed**, each with the package it conflicts with, and **Remove and Install** stays disabled until you tick that you want them removed. pacman then removes them and installs the new packages in one transaction. Installed packages that depend on a removed one are checked as pacman checks them: one that only needs `nvidia-utils` (such as `nvidia-prime`) keeps working because `nvidia-580xx-utils` provides it; one that needs a specific version (`lib32-nvidia-utils` needs `nvidia-utils=<version>`) makes the confirmation say so, and nothing runs
- **Command line**: `explorer --install <pkg>...` shows the install confirmation for repository packages and `explorer --settings` opens the Settings tab; a running Explorer takes the request (see [Command line](#command-line))
- **Progress and logs**: repository operations show pacman's real progress; AUR operations show their steps (fetching, review, dependencies, building with makepkg, installing; "step i of n" for several packages), with the helper's progress during the installs and makepkg's current stage while it builds. The log under **Show Logs** shows the last 5000 lines of output; **Copy Log** and **Save Log...** give the whole log of the last operation
- **Repository settings**: Turn on multilib, ALG's own repositories (`[alg-repo]` for ALG apps such as archer, explorer and calamares; `[alg-settings]` for the desktop defaults) and Chaotic-AUR from the Settings tab. The live ISO ships only Arch's `[core]` and `[extra]`, so installed systems get the ALG repositories only when you enable them here. Chaotic-AUR is set up the way [its documentation](https://aur.chaotic.cx/docs#setup) describes: its signing key is received from keyserver.ubuntu.com (pinned by fingerprint) and locally signed, `chaotic-keyring` and `chaotic-mirrorlist` are installed from Chaotic-AUR's CDN, and `[chaotic-aur]` is appended to `pacman.conf`; then Explorer offers the full `pacman -Syu`. The key is set up again every time, since a new pacman keyring (the live ISO makes one on every boot) lacks it; run **Setup Chaotic-AUR** again to repair it
- **System checks at launch**: A strip above the tabs shows whether packages can be installed: the pacman keyring exists (or is still being prepared by `pacman-init.service`), no other package manager holds the database lock, the package lists have been downloaded and are recent (24 hours by default; set in Settings), and every enabled repository has a mirror. Each problem comes with a fix where Explorer has one: **Set Up Keys** (`pacman-key --init` and `--populate`), **Remove Stale Lock** (only when no pacman runs), **Update System** (the full `pacman -Syu`) or **Open Mirror Settings** (starts Archer). While a check fails, Install, Remove and Update are disabled with the reason as their tooltip; browsing and search keep working. Out-of-date package lists only warn. The strip hides itself once everything passes
- **Plain-language errors**: When an operation fails, Explorer says why in a sentence above the log (signing keys missing or out of date, another package manager running, downloads failing, files in the way, missing dependencies, a full disk) and, where there is a safe fix, offers it. Signature errors from an outdated `archlinux-keyring` are fixed the way the Arch wiki recommends: `pacman -Sy archlinux-keyring && pacman -Su`, as one operation, after you confirm. Files in the way are only listed: Explorer never runs `--overwrite` for you
- **Modern UI**: Clean, dark-themed interface with responsive design
- **Privileged helper**: Repository installs, removals, upgrades and `pacman.conf` changes run in `explorer-helper`, a small root D-Bus service that asks polkit first; the app itself never runs as root
- **AUR builds without an AUR helper**: Explorer fetches AUR packages with git, shows you each PKGBUILD to approve, builds them with makepkg as your user and installs the result through `explorer-helper`; no yay or paru needed
- **Thread-Safe**: Uses modern C++ threading features for safe concurrent operations
- **Comprehensive Logging**: [spdlog](https://github.com/gabime/spdlog)-backed logging with configurable verbosity (see [Logging](#logging) below)

## Technology Stack

- **Language**: C++20
- **GUI Framework**: Qt6 (Widgets)
- **Package Management**: libalpm (Arch Linux Package Manager library)
- **AUR Integration**: AUR RPC API via Qt Network + Chaotic AUR Support
- **Build System**: CMake
- **Threading**: Qt Concurrent & STL threading

## Prerequisites

### Build Dependencies

```bash
sudo pacman -S base-devel cmake qt6-base qt6-svg alpm pkgconf spdlog catch2
```

At runtime Explorer also needs `polkit` and a polkit authentication agent
(every desktop edition ships one), and the D-Bus system bus. Building AUR
packages needs `git` and `base-devel` (makepkg).

`catch2` is only needed to build the test suite (see [Testing](#testing) below); pass `-DBUILD_TESTING=OFF` to `cmake` to skip it.

## Building

1. Clone the repository:
```bash
git clone https://github.com/arch-linux-gui/explorer.git
cd explorer
```

2. Run Build Script
```bash
# This will create a build directory.
./build.sh
```

Binary will be in the build directory.

## Installing

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j$(nproc)
sudo cmake --install build
```

`cmake --install` puts the app and its privileged helper in place:

| File | Purpose |
|---|---|
| `/usr/bin/explorer` | The app (runs as the user) |
| `/usr/lib/explorer/explorer-helper` | Root helper, started on demand by D-Bus |
| `/usr/share/dbus-1/system.d/org.arkalinuxgui.Explorer1.conf` | Lets only root own the helper's bus name |
| `/usr/share/dbus-1/system-services/org.arkalinuxgui.Explorer1.service` | D-Bus activation of the helper |
| `/usr/lib/systemd/system/explorer-helper.service` | systemd unit the activation uses |
| `/usr/share/polkit-1/actions/org.arkalinuxgui.explorer.policy` | polkit actions `org.arkalinuxgui.explorer.manage-packages` (install, remove, upgrade, set up the pacman keyring, remove a stale lock; `auth_admin_keep`) and `org.arkalinuxgui.explorer.configure-repositories` (`pacman.conf` changes; `auth_admin`) |
| `/usr/share/applications/explorer.desktop`, `/usr/share/pixmaps/explorer.png` | Menu entry and icon |

Packagers: install with `DESTDIR` as usual. Use `/usr` as the prefix: the
D-Bus and polkit files must end up in the system directories to take effect.

### How privileges work

Explorer runs as the user. Browsing, searching and update checks read the
local pacman databases and `/etc/pacman.conf` directly. Anything that needs
root goes over the system bus to `explorer-helper`
(`org.arkalinuxgui.Explorer1`): the helper checks polkit for the calling
process, then runs `pacman` with a fixed argument list and streams its
output back to that caller only. It handles one operation at a time and
exits after a minute without work.

AUR packages are built by Explorer itself, as the user, never as root: it
clones the package's AUR repository into `~/.cache/explorer/aur/<pkgbase>`,
reads its `.SRCINFO` (as data; nothing from the AUR runs yet), resolves the
dependencies (installed, then the repositories, then the AUR by exact name)
and shows every PKGBUILD, with the changes since the last fetch, for
approval. Only then does it ask the helper to install the repository
dependencies (`Install`, as dependencies, with `--needed`), and builds each AUR package in
dependency order with `makepkg` (without `-s`) and passes the built files
to the helper as open file descriptors (`InstallBuilt`). Explorer does not
use `pkexec` or `sudo` anywhere.

makepkg checks signed sources against your own GnuPG keyring and never
imports keys, so before building a package whose `.SRCINFO` lists
`validpgpkeys` (spotify, for example) Explorer adds the missing ones to
your keyring: from the package's `keys/pgp/<fingerprint>.asc`, otherwise
with `gpg --recv-keys` from gpg's default keyserver and then
keyserver.ubuntu.com. Only full fingerprints are used. If a key still
can't be imported, the build stops before makepkg and says which key to
import by hand; signature checks are never skipped.

Installing packages that conflict with installed ones goes through
`InstallRemovingConflicts`: the app sends the packages to install and the
installed packages you agreed to remove in the confirmation. The helper
works out again, as root and from the package databases pacman is about to
use, which installed packages that installation removes, and runs pacman
(with `--ask=4`, which answers only pacman's "remove the conflicting
package?" question with yes) only if they are exactly the ones you
confirmed. Otherwise nothing is installed and Explorer says what changed;
if pending updates were part of the request, the system upgrade still runs
(`pacman -Su`), so the refreshed package lists never leave the system partly
upgraded.

## Running

### From Build Directory

```bash
./build/explorer
```

The app from the build directory talks to the helper installed on the system
(D-Bus starts `/usr/lib/explorer/explorer-helper`, not the one in your build
directory). Without an installed helper, browsing works but installs,
removals, upgrades and repository changes fail with "explorer-helper is not
installed".

For development without installing anything, run the freshly built helper on
your session bus and point the app at it:

```bash
EXPLORER_HELPER_PACMAN=/path/to/fake-pacman \
EXPLORER_HELPER_PACMAN_KEY=/path/to/fake-pacman-key \
EXPLORER_HELPER_PACMAN_CONF=/tmp/test-pacman.conf \
    ./build/src/daemon/explorer-helper --session-bus &
EXPLORER_HELPER_BUS=session ./build/explorer
```

With `--session-bus` the helper refuses to run as root, asks a polkit
authority on the session bus (normally there is none, so every request is
refused unless you provide a stub, as `tests/test_helper_integration.cpp`
does) and honours the `EXPLORER_HELPER_*` test variables; without
`--session-bus` they are ignored. `EXPLORER_HELPER_BUS=session` only changes
which bus the unprivileged app connects to.

### From System Installation (if installed)

```bash
explorer
```

## Command line

```
explorer [--install <package>... | --settings] [-v|-vv] [-D <level>]
explorer --help | --version
```

| Option | What it does |
|---|---|
| (none) | Opens Explorer. |
| `--install <package>...` | Opens Explorer with its install confirmation (the transaction preview) for these repository packages: what gets installed, updated and removed, and the download size. Nothing changes before you confirm. Packages that are installed and up to date are left alone (`--needed`). Names that no enabled repository has (by name or what a package provides, as `pacman -S` resolves them) are listed and left out; if none is left, nothing starts and **Open Settings** is offered, for example to enable Chaotic-AUR. While updates are pending, the confirmation includes them and the install is `pacman -Syu --needed -- <packages>`, one transaction, never a partial upgrade. Installed packages in conflict are handled as described under *Conflicting packages* above. Progress, the log and the failure explanations are the usual ones. Package names are lowercase letters, digits and `@ . _ + -`, not starting with `-` or `.`; at most 64. |
| `--settings` | Opens Explorer on the Settings tab (repositories, Chaotic-AUR). |
| `-h`, `--help` / `--version` | Prints the usage or the version and exits. |
| `-v`, `-vv`, `-D <level>` | Log verbosity (see [Logging](#logging)). |

There is one Explorer per user. If one is already running, a new `explorer`
command passes its request to it and exits: the running window comes to the
front (on Wayland, if the launching app passed an `XDG_ACTIVATION_TOKEN`)
and selects Settings or opens the install confirmation. If that window is
still busy with another install, it says so and starts nothing.

Exit status: 0 when Explorer ran, or the running Explorer accepted the
request (the installation itself happens in the window, after you confirm);
1 if the running Explorer refused the request or did not answer; 2 for an
unknown option or invalid arguments (with the usage on stderr).

**archer** (ALG's welcome app) uses this for its *Hardware and Drivers* page:
it no longer installs packages itself but runs, for example,

```bash
explorer --install nvidia-580xx-dkms nvidia-580xx-utils nvidia-580xx-settings linux-headers
```

With `nvidia-open`, `nvidia-utils` and `nvidia-settings` installed, Explorer
shows those (and `libxnvctrl`, which conflicts with `libxnvctrl-580xx`, a
dependency of `nvidia-580xx-settings`) under **Will be removed**; on
confirmation explorer-helper runs `pacman -S --noconfirm --needed --ask=4 --
<packages>` (with pending updates: `pacman -Sy --noconfirm`, then `pacman -Su
--noconfirm --needed --ask=4 -- <packages>`). The `nvidia-580xx-*` packages
come from Chaotic-AUR; without it enabled, they are reported as not found
and **Open Settings** is offered.

## Logging

Explorer logs via [spdlog](https://github.com/gabime/spdlog) to standard
output. By default it logs at `debug` level in a development build and
`info` level in a Release build (`-DCMAKE_BUILD_TYPE=Release`).

Verbosity can be raised with `-v` flags or set explicitly with `-D <N>`:

| Flag       | Level        |
|------------|--------------|
| *(none)*   | `debug` (dev build) / `info` (Release build) |
| `-v`       | `debug`      |
| `-vv`      | `trace`      |
| `-D <N>`   | explicit level by number — `0`=trace, `1`=debug, `2`=info, `3`=warn, `4`=err, `5`=critical, `6`=off |

`-D <N>` takes precedence over `-v` if both are given. Examples:

```bash
# Default verbosity
./build/explorer

# Debug-level logging
./build/explorer -v

# Most verbose (trace)
./build/explorer -vv

# Explicit level: warnings and above only
./build/explorer -D 3
```

## Testing

Explorer has a [Catch2](https://github.com/catchorg/Catch2)-based unit test
suite, run through CTest: pure logic (AUR JSON and `.SRCINFO` parsing,
`pacman.conf` parsing and editing, progress-output parsing, the helper's
command building), plus an integration test that runs the real
`explorer-helper`, `HelperClient` and `PackageManager` on a private session
bus (`dbus-run-session`) with a stub polkit and a fake pacman. Nothing in
the test suite needs root or touches the system's pacman. `AlpmWrapper`
still talks to the real `libalpm` and isn't covered yet.

```bash
cd build
ctest --output-on-failure
```

## License

This project is part of the Arch Linux GUI project.
It is distributed under the MIT License. Check LICENSE.

## Credits

- **Author**: DemonKiller
- **Original Project**: Wails-based ALG App Store (predecessor of Explorer)
- **Rewrite**: Qt6/C++ implementation
- **Community**: Arch Linux and Qt communities

## Contact

For issues, questions, or contributions, please visit:
- GitHub: https://github.com/arch-linux-gui/explorer
- Website: https://arkalinuxgui.org
- Discord: https://discord.com/invite/NgAFEw9Tkf