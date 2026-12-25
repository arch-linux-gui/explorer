# Contributing to ALG Welcome

Contributions are welcome and appreciated! To contribute:

- Code follows C++20 standards
- Proper error handling and logging
- Thread safety for concurrent operations
- Qt best practices for GUI code
- Comments for complex logic

### How to contribute
1. **Fork the Repository.**
2. **Create a New Branch** for your feature or bug fix:
   ```bash
   git checkout -b feature/your-feature-name
   ```
3. **Make Your Changes:**
   - Follow modern C++20 best practices
   - Use Qt6 APIs and conventions
   - Ensure code compiles without warnings
   - Test on your desktop environment (KDE, GNOME, or Xfce)
4. **Commit Your Changes** and push your branch:
   ```bash
   git commit -m "Add new feature or fix bug"
   git push -u origin feature/your-feature-name
   ```
5. **Open a Pull Request** describing your changes.


## Project Structure

```
├── assets
│   ├── explorer.desktop
│   └── explorer.png
├── build.sh
├── CMakeLists.txt
├── CONTRIBUTING.md
├── DEVELOPER_GUIDE.md
├── LICENSE
├── QT_REWRITE_SUMMARY.md
├── README.md
├── src
│   ├── core
│   │   ├── alpm_wrapper.cpp
│   │   ├── alpm_wrapper.h
│   │   ├── aur_helper.cpp
│   │   ├── aur_helper.h
│   │   ├── package_manager.cpp
│   │   ├── package_manager.h
│   │   ├── pacman_conf.cpp
│   │   ├── pacman_conf.h
│   │   ├── progress_tracker.cpp
│   │   ├── progress_tracker.h
│   │   └── CMakeLists.txt
│   ├── gui
│   │   ├── home_widget.cpp
│   │   ├── home_widget.h
│   │   ├── installed_widget.cpp
│   │   ├── installed_widget.h
│   │   ├── mainwindow.cpp
│   │   ├── mainwindow.h
│   │   ├── package_card.cpp
│   │   ├── package_card.h
│   │   ├── package_details_dialog.cpp
│   │   ├── package_details_dialog.h
│   │   ├── search_widget.cpp
│   │   ├── search_widget.h
│   │   ├── settings_widget.cpp
│   │   ├── settings_widget.h
│   │   ├── updates_widget.cpp
│   │   ├── updates_widget.h
│   │   └── CMakeLists.txt
│   ├── main.cpp
│   └── utils
│       ├── logging.cpp
│       ├── logging.h
│       ├── types.h
│       ├── version.h.in
│       └── CMakeLists.txt
├── stylesheet.qss
├── tests
│   ├── test_aur_helper.cpp
│   ├── test_pacman_conf.cpp
│   ├── test_progress_tracker.cpp
│   └── CMakeLists.txt
└── TODO.md

7 directories, 40 files
```

## Understanding the code
### Core
#### AlpmWrapper (Singleton)
Wraps libalpm functionality with thread-safe operations:
- Package searching
- Installed package enumeration
- Update detection
- Package information retrieval

libalpm reads `pacman.conf` only when the handle is opened and keeps the
databases it has read, so the handle must be reopened when they change
(`AlpmWrapper::reload()`, in one step under the lock). The GUI does this in
one place only: `gui/state_reloader` (`StateReloader`) reloads on the thread
pool after every completed operation, after a repository change in Settings
(enabling Chaotic-AUR, say) and on **File > Refresh** (F5) and the Installed
and Updates pages' buttons, then emits `reloaded()`, and `MainWindow` has
every page fetch its data again. Requests coalesce, and wait while an
operation runs (`core/reload_scheduler`). A reload never syncs the databases
(no `pacman -Sy`); new package lists come only with `pacman -Syu`. Don't
call `release()`/`initialize()` to refresh: a query in between finds no
handle.

#### AurHelper
Handles AUR integration:
- Package search via AUR RPC API
- Package information retrieval
- Update checking for AUR packages

#### PackageManager (Singleton)
Runs package operations, one at a time, and reports them with
`operationStarted`/`operationOutput`/`operationCompleted`/`operationError`:
- Repository install/uninstall/update and the system upgrade go through
  `HelperClient` to `explorer-helper`
- AUR installs and upgrades go to an `AurBackend`; `MainWindow` installs
  an `AurPipelineBackend` with `setAurBackend()` at startup
- Cancel asks the helper to interrupt its pacman (`Cancel(id)`), or the
  AUR backend to stop its current step

#### LaunchRequests and SingleInstance
`launch_request.{h,cpp}` parses explorer's command line (QCommandLineParser:
`--install <pkg>...`, `--settings`, `--help`, `--version`; anything else is
a usage error, exit code 2) into a `LaunchRequest`, and encodes and decodes
the message that carries one to a running explorer. `single_instance.{h,cpp}`
makes explorer single-instance per user:

- The first explorer listens on `<XDG_RUNTIME_DIR>/explorer-<uid>.socket`
  (QLocalServer with `UserAccessOption`; connections from another uid are
  dropped after an `SO_PEERCRED` check).
- A second explorer connects, sends its request and exits 0 on `ok`, or
  prints the error and exits 1 on `error <text>` or no answer within 5 s. It
  blocks in `waitFor*()` while doing so: it has no window and exits right
  after, so nothing is frozen.
- `<socket>.lock` (QLockFile) is held from the connection attempt until the
  first explorer listens, so two explorers started at once never both
  listen. A socket file nobody answers on (a crashed explorer's) is removed
  with `QLocalServer::removeServer()` before listening.
- The message is UTF-8 lines: `explorer-launch 1`, `action show|settings|
  install`, an optional `token <XDG activation token>`, one `package <name>`
  per package, then an empty line. The receiver checks it again
  (`LaunchRequests::decode`): known keys only, at most 16 KiB, at most 64
  packages, names matching `[a-z0-9@_+][a-z0-9@._+-]*` and at most 128
  characters, tokens printable ASCII. A rejected message is answered with
  `error <reason>` and not acted on. `requestReceived` is emitted from the
  event loop, not from inside the socket's signal.
- `MainWindow::handleLaunchRequest()` raises the window (setting
  `XDG_ACTIVATION_TOKEN` for Qt's xdg-activation support on Wayland), then
  selects Settings or opens an `InstallRequestDialog`.

The tests run a primary instance in the test process and the second one on
a `QThread`, with the socket in a temporary directory.

#### HelperClient
Asynchronous client of the `org.arkalinuxgui.Explorer1` D-Bus interface
(`helper_client.h`). Each call returns a request id; operations report
`operationStarted`, `operationOutput` lines and one `operationFinished`;
refusals (not authorized, busy, invalid argument, helper not installed)
arrive as `requestFailed` with a user-facing message. `SettingsWidget` has
its own instance for repository changes and the stale-lock removal;
`SystemCheckStrip` has one for `InitializeKeyring` and `RemoveStaleLock`.

### explorer-helper (src/daemon)
The root D-Bus helper. It is D-Bus activated on the system bus, checks
polkit before every method, validates package names, builds pacman's argv
itself (`--` before targets, never a shell), sends output only to the
caller, and exits when idle. `chaotic_aur.{h,cpp}` holds the Chaotic-AUR
setup that enabling `chaotic-aur` runs every time, after Chaotic-AUR's
instructions: the pinned key fingerprint, keyserver and package URLs, the
`pacman-key --recv-keys`/`--finger`/`--lsign-key` and `pacman -U` argv,
and the check that the received key has the pinned fingerprint.
`keyring_setup` holds `InitializeKeyring`'s `pacman-key --init`/`--populate`
steps and when it is refused (`pacman-init.service` running, `db.lck`
present); `stale_lock` removes `db.lck` only if it is a regular file and no
pacman runs. `helper_core` holds its D-Bus-free logic and
is unit tested; `tests/test_helper_integration.cpp` runs the binary end to
end on a session bus. `--session-bus` and the `EXPLORER_HELPER_*`
variables exist for tests only, are ignored on the system bus, and
`--session-bus` is refused as root.

#### Conflict removals (InstallRemovingConflicts)
`pacman --noconfirm` answers "A and B are in conflict. Remove B?" with no,
so an install that replaces an installed package (another NVIDIA driver
generation) fails. Explorer handles it in three steps:

1. **Preview.** `AlpmWrapper::previewInstall(InstallPreviewRequest)` with
   `removeConflicts` answers libalpm's `ALPM_QUESTION_CONFLICT_PKG` with yes
   during `alpm_trans_prepare` (never committed) and records which installed
   package each conflict removes (`TransactionPreview::conflictRemovals`,
   `PreviewEntry::conflictsWith`). libalpm then checks the dependencies of
   what stays against the removals, as pacman does: a provider in the
   transaction satisfies an unversioned dependency (`nvidia-prime` on
   `nvidia-utils`), a versioned one it cannot satisfy fails the preview with
   the package named. `needed` and `upgradeSystem` preview `--needed` and
   `-Su` (the pending updates join the transaction).
2. **Confirmation.** `TransactionPreviewDialog` lists the removals under
   "Will be removed" and enables "Remove and Install" only after the user
   ticks the checkbox; `conflictRemovals()` is what was confirmed.
3. **Helper.** `InstallRemovingConflicts(names, conflicts, upgrade)` (with
   upgrade: `pacman -Sy` first) computes the same preview as root with
   `AlpmWrapper::previewInstallFor()` (a libalpm handle of its own, on a
   worker thread) and goes on only if `ConflictCheck::evaluate()` finds
   exactly the confirmed set; then `pacman -S|-Su --noconfirm --needed
   --ask=4 -- names`. pacman answers every question as `--noconfirm` does
   and then inverts those whose `ALPM_QUESTION_*` bit is set in `--ask`;
   4 is `ALPM_QUESTION_CONFLICT_PKG`, so only the conflict answer changes.
   The client's list is never passed to pacman: it can only make the check
   fail, never add a removal. A conflict that appears with the refreshed
   databases stops the install after the `-Sy`; the helper then runs
   `pacman -Su --noconfirm` (`HelperCommands::finishUpgrade()`) so the
   refresh never leaves a partial upgrade, and the operation still reports
   the refusal (the next preview shows the new conflict).

`Install` and `UpgradeAndInstall` are unchanged and still refuse
conflicts; `PackageManager::installRepoPackages()` picks one of the three.

#### Operation progress
explorer-helper runs pacman on a pseudo-terminal (`daemon/pseudo_terminal`)
in the C.UTF-8 locale, so pacman draws its progress bars and writes its
output as it happens (to a pipe it writes in blocks: nothing of a download
arrived until it was over). `daemon/pacman_output` turns that stream into
log lines without the bars, and into an `OperationProgress`
(`core/operation_progress.h`): the phase, item i of n, and an overall
percentage that weights the phases (downloads 60, checks 10, package
changes 20, hooks 5; a removal is changes 90, hooks 10) and never goes
back. The helper sends it as the `OperationProgress` D-Bus signal whenever
it changes. In the GUI, `ProgressTracker` turns reports into the label text
and the bar (indeterminate until the total is known; it only moves
forward), and `gui/progress_view.h` applies that to the widgets. The parser
is tested with recorded pacman output in `tests/fixtures/pacman`.

AUR operations have no pacman progress of their own. `core/aur_progress`
(`AurProgress`) splits one into weighted segments once its plan is known
(resolving and review 1, repository dependencies 2, then per AUR base:
build 6, install 1; `upgradeAll()` gives `pacman -Syu` the first 50%). The
helper steps forward the helper's `OperationProgress` into their segment;
fetching and makepkg are indeterminate, and a build shows makepkg's
current `==> ` stage. `AurPipelineBackend` emits the result as
`AurBackend::progress(text, percent)`, `PackageManager` as
`operationStatus()`, and `ProgressTracker::onStatus()` applies it.

The operation logs (`gui/operation_log_view`) are a `QPlainTextEdit`
capped at 5000 lines, filled every 100 ms in one insertion, following new
output only when scrolled to the bottom. `core/operation_log`
(`OperationLog`) keeps the whole output of the last operation for **Copy
Log** and **Save Log...**.

The helper logs each operation's timings to the journal (`journalctl -u
explorer-helper -o short-precise`): when pacman starts, its first output,
each phase, and when it exits, in milliseconds since the request was
authorized.

#### Failed operations
`core/operation_failure` classifies a failed operation from its log lines
(pacman's C-locale messages) into an `OperationFailure`: the kind (keyring
not set up, signature problem, database locked, download failed,
conflicting files, broken or unsatisfiable dependencies, package conflicts,
target not found, disk full, or Unknown) and the packages, files, lock file
or partition named. When several show, the root cause wins (a lock over
everything, a missing keyring over the signature errors it causes). It is
tested with recorded pacman failures (`tests/fixtures/pacman/fail-*.raw`)
and snippets. `gui/failure_explanation` words it (translated) above the log
in `PackageDetailsDialog` and `UpdatesWidget`, with a button for the safe
fixes: `PackageManager::refreshKeyring()` (the helper's `RefreshKeyring`:
`pacman -Sy --needed archlinux-keyring`, then `pacman -Su` only if that
succeeded, in one operation so no partial upgrade is left), a repository
upgrade, or `PackageManager::requestKeyringSetup()`, which emits
`keyringSetupRequested()` for the keyring setup to handle (and returns
false while nothing is connected, so the panel shows the `pacman-key`
commands instead). To recognise a new failure, add its message to
`operation_failure.cpp` with a test, then its text to `failure_explanation.cpp`.

#### pacman_conf / progress_tracker
Pure, dependency-free logic pulled out of GUI classes specifically so it can
be unit tested: `pacman_conf` scans `pacman.conf` text for the state of
a repository section such as `[multilib]` or `[alg-repo]` (`SettingsWidget` reads the file and calls
into it); `progress_tracker` decides what an operation's progress label and
bar show (`PackageDetailsDialog` and `UpdatesWidget` apply it to their
widgets). When adding logic to a GUI class, prefer this pattern — a free
function in `core` taking plain data in and returning plain data out — over
burying it in a slot that touches widgets directly, so it stays testable.

#### System checks
`core/system_checks` decides, unprivileged, whether packages can be
installed: the keyring (`<GpgDir>/pubring.gpg` or `pubring.kbx`, not
empty; "preparing" while `pacman-init.service` is starting or queued,
asked over D-Bus by `core/systemd_unit`), the lock (`<DBPath>/db.lck`,
with `ProcScan` telling a running pacman from a stale lock), the package
lists (`<DBPath>/sync/<repo>.db` for every enabled repository: missing
blocks, the newest one older than the Settings threshold warns) and the
mirrors (an active `Server` line for every enabled repository, its own or
in an `Include` file). `takeSnapshot()` does the file reads with paths from
`SystemChecks::Paths`; everything else is pure and gives one `Result` per
check. `gui/system_check_strip` runs it on the thread pool and shows it;
`gui/action_gate` disables guarded Install/Remove/Update buttons while
`blockingReason()` names a reason. Never-downloaded lists do not block
upgrades, since `pacman -Syu` is what downloads them. New package action
buttons should be guarded with `ActionGate::instance().guard(button,
operation)`.

### GUI Components
- **MainWindow**: Tabbed interface container
- **SystemCheckStrip**: The system checks above the tabs, with their fixes
- **HomeWidget**: Featured packages display
- **SearchWidget**: Package search with filtering
- **InstalledWidget**: Installed package browser
- **UpdatesWidget**: Update management
- **PackageCard**: Reusable package display widget
- **PackageDetailsDialog**: Detailed package information
- **TransactionPreviewDialog**: What an install or removal changes, with
  the confirmation of conflict removals
- **InstallRequestDialog**: `explorer --install`: looks the names up,
  plans the system update if updates are pending, opens the preview and
  runs the install with progress, log and failure explanation

## Design Decisions

### Modern C++ Features

- **Smart Pointers**: `std::unique_ptr` and `std::shared_ptr` for automatic memory management
- **Move Semantics**: `std::move()` for efficient resource transfer
- **Auto Type Deduction**: Cleaner, more maintainable code
- **Range-based Loops**: Cleaner iteration
- **Lambda Functions**: Inline callbacks and signal connections

### Thread Safety

- **Mutexes**: `std::mutex` and `std::lock_guard` for critical sections
- **Qt Concurrent**: `QtConcurrent::run()` for background operations
- **Signal/Slot**: Qt's thread-safe communication mechanism

### Singleton Pattern

Used for `AlpmWrapper` and `PackageManager` to ensure:
- Single libalpm handle instance
- Centralized package operation management
- Thread-safe access

## Logging

Logging is done with [spdlog](https://github.com/gabime/spdlog), called
directly at each call site:

```cpp
spdlog::info("Informational message");
spdlog::warn("Warning message");
spdlog::error("Error message");
spdlog::debug("Debug message");
```

Dynamic (non-literal) messages must be passed as a format argument, not as
the format string itself, so content containing `{`/`}` (package output,
JSON, file contents, etc.) can't be misparsed as a format placeholder:

```cpp
spdlog::info("{}", someQString.toStdString());
```

`Log::init(argc, argv)` (in `src/utils/logging.h`) is called at the very
start of `main()`, before `QApplication` is constructed. It parses and
strips verbosity flags from argv and sets the logger's level:

- No flags: `debug` in dev builds, `info` in Release builds (`NDEBUG`)
- `-v`: `debug`
- `-vv` (or more `v`s): `trace`
- `-D <N>`: explicit `spdlog::level::level_enum` value (`0`=trace .. `6`=off),
  overriding `-v` when both are given

Logs are output to standard output and can be redirected for persistent logging.

## Testing

Unit tests use [Catch2](https://github.com/catchorg/Catch2) (v3, system
package `catch2`) driven through CTest, and live in `tests/`:

```bash
cd build
ctest --output-on-failure
```

**Unit tests cover pure logic.** `AlpmWrapper` is a hard singleton that
talks to the real `libalpm` and isn't mocked yet — a full ALPM mock backend
is planned once the architecture cleanup gives it a real seam to mock
against. `HelperClient`, `PackageManager` and `explorer-helper` are covered
by the integration test (`helper_integration`), which CTest runs under
`dbus-run-session` with a stub polkit authority and a fake pacman script;
it never needs root and is skipped when run as root. The unit tests cover
free functions that take plain data (a `QJsonObject`, a `QString`) and
return plain data, with no Qt Widgets or I/O, for example:

- `AurHelper::parseAurPackage` — AUR JSON → `PackageInfo`
- `PacmanConf::isRepositoryEnabled` — `pacman.conf` section-state parsing
- `PacmanConfEdit::setRepositoryEnabled` — enabling or disabling a section,
  given the lines a new section gets (`HelperCommands::defaultSectionBody`)
- `PacmanOutput` — pacman's terminal output → log lines and `OperationProgress`
- `ProgressTracker` — progress reports and AUR stage lines → label text and bar value
- `SystemChecks` — keyring, lock, package list and mirror checks on a temporary tree
  (fake `/proc`, file times set by the test)
- `OperationFailures::classify` — a failed operation's log lines → why it failed
- `AurProgress` — AUR pipeline stages and helper reports → weighted overall progress
- `OperationLog` — operation output → log lines, batches for the view, the whole log
- `PartialUpgrade::planRepoInstall` — pending updates → plain install or `-Syu --needed -- <pkg>`
- `PartialUpgrade::planSingleUpdate` — "Update" on one package → AUR rebuild, plain `-Syu`, or `-Syu` after asking
- `PartialUpgrade::planAurDependencies` — an AUR plan's repository packages and pending updates → `-S --asdeps` or ask, then `UpgradeAndInstallDeps`

`explorer_gui_tests` covers `ActionGate` on Qt's offscreen platform.

When you add a test-worthy piece of logic to a GUI class, pull it out the
same way (see [pacman_conf / progress_tracker](#pacman_conf--progress_tracker)
above) rather than writing it inline in a slot.

`BUILD_TESTING` (from CMake's built-in `CTest` module, default `ON`) gates
the `tests/` subdirectory and the `find_package(Catch2 3 REQUIRED)` call —
pass `-DBUILD_TESTING=OFF` to skip both if you don't have `catch2` installed.

## AUR Builds

Explorer builds AUR packages itself; there is no yay/paru dependency.
`AurPipelineBackend` (`core/aur_pipeline_backend.*`) is the state machine:

1. **Resolving**: AUR RPC lookups give each name's pkgbase; `AurBuildJob`
   clones (or pulls) `~/.cache/explorer/aur/<pkgbase>` and reads the
   committed `.SRCINFO` (never `makepkg --printsrcinfo`, which would run the
   PKGBUILD); `planAurBuild()` is re-run until nothing is missing.
2. **Confirming the upgrade** (only if the plan needs repository packages
   and repository updates are pending, `PartialUpgrade::planAurDependencies`;
   never during `upgradeAll()`): `upgradeConfirmationRequested()`;
   `MainWindow` opens the "Updates are pending" box and answers
   `acceptUpgrade(id)`/`rejectUpgrade(id)`. Installing the dependencies with
   `pacman -S` from the newer databases would be a partial upgrade.
3. **Reviewing**: `reviewRequested(AurReview)` for every base in build
   order, the first one with the plan summary; `MainWindow` shows a
   `PkgbuildReviewDialog` and answers `acceptReview(id)`/`rejectReview(id)`.
   Nothing is installed or built before every PKGBUILD is approved.
4. One helper `Install(repoPackages, asDeps=true)` (`pacman -S --needed`),
   or after an accepted upgrade `UpgradeAndInstallDeps(repoPackages)`
   (`pacman -Syu --needed -- <deps>`, then `pacman -D --asdeps -- <deps>`;
   not `--asdeps` on the `-Syu`, which would mark every upgraded package as
   a dependency), then for each base:
   re-check its dependencies, `makepkg --noconfirm` (no `-s`, as the user),
   `InstallBuilt(fds, asDeps)` with only the requested split packages.

`upgradeAll()` runs `Upgrade()` first, then the same steps for installed
foreign packages with AUR updates. The system pieces (libalpm lookups, the
AUR RPC, git/makepkg paths, the helper via `HelperOperations`) are
injectable; `tests/test_aur_pipeline_backend.cpp` drives it with fakes and
the integration test runs it against the real helper with a real makepkg.

## Privileges

Explorer itself never runs as root. Root operations (repository installs,
removals and upgrades, `UpgradeAndInstall`, the single `pacman -Syu
--needed -- <pkg>` transaction for installing while updates are pending,
`UpgradeAndInstallDeps`, the same for an AUR build's repository
dependencies followed by `pacman -D --asdeps` for them,
`InstallRemovingConflicts`, an install that removes the conflicting
installed packages the user confirmed,
updating `archlinux-keyring` followed by a full
upgrade (`RefreshKeyring`), enabling or disabling `multilib`, `alg-repo`,
`alg-settings` or `chaotic-aur` (including Chaotic-AUR's key, keyring and
mirrorlist), removing a stale pacman lock, setting up a missing pacman
keyring) are methods of `explorer-helper` on the
system bus, authorized by polkit:

- `org.arkalinuxgui.explorer.manage-packages` (`auth_admin_keep`; also
  `RefreshKeyring`, which installs and upgrades packages like `Upgrade`)
- `org.arkalinuxgui.explorer.configure-repositories` (`auth_admin`)

`cmake --install` installs the helper to `/usr/lib/explorer/`, together
with its D-Bus policy and activation files, systemd unit and polkit policy
(see the README). An `explorer` run from the build directory uses the
helper installed on the system; to try changes to the helper without
installing it, run `build/src/daemon/explorer-helper --session-bus` and
start the app with `EXPLORER_HELPER_BUS=session` (see the README and the
integration test for a stub polkit and fake pacman).

New privileged features belong in the helper as a narrow method with
validated arguments; the app never elevates a process itself.
