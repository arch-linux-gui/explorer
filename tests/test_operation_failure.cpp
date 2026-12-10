// OperationFailures::classify (src/core) on recorded pacman output, read the
// way explorer-helper reads it (PacmanOutput, hence this test target), and
// on short snippets of pacman's messages for the failures not recorded.
#include "../src/core/operation_failure.h"
#include "../src/daemon/pacman_output.h"

#include <QFile>

#include <catch2/catch_test_macros.hpp>

namespace
{

using Kind = OperationFailure::Kind;

// The log lines explorer-helper sends for a recorded pacman run.
QStringList fixtureLines(const char* name)
{
    QFile file(QStringLiteral(PACMAN_FIXTURE_DIR "/%1").arg(QLatin1String(name)));
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QByteArray data = file.readAll();
    PacmanOutput output;
    QStringList lines;
    for (qsizetype i = 0; i < data.size(); i += 100)
    {
        lines << output.feed(data.mid(i, 100)).lines;
    }
    lines << output.finish().lines;
    return lines;
}

OperationFailure classifyFixture(const char* name)
{
    // What PackageManager and the helper add after pacman's own output.
    return OperationFailures::classify(fixtureLines(name) << QStringLiteral("pacman exited with code 1"), 1);
}

Kind kindOf(const QStringList& lines)
{
    return OperationFailures::classify(lines, 1).kind;
}

}  // namespace

TEST_CASE("Successful operations are never failures", "[operation_failure]")
{
    // A failing hook prints "error:" even though pacman succeeds.
    CHECK(OperationFailures::classify({ "error: command failed to execute correctly" }, 0).kind == Kind::None);
    CHECK(OperationFailures::classify(fixtureLines("install.raw"), 0).kind == Kind::None);
}

TEST_CASE("Recorded successful output has nothing a failure would match", "[operation_failure]")
{
    // "checking for file conflicts", "looking for conflicting packages",
    // "error: command failed to execute correctly" (a hook) must not match.
    for (const char* name : { "install.raw", "remove.raw", "download-single.raw", "download-multi.raw", "sync.raw" })
    {
        INFO(name);
        CHECK(classifyFixture(name).kind == Kind::Unknown);
    }
}

TEST_CASE("Recorded pacman failures are recognised", "[operation_failure]")
{
    SECTION("database locked, with the lock file")
    {
        const OperationFailure failure = classifyFixture("fail-db-locked.raw");
        CHECK(failure.kind == Kind::DatabaseLocked);
        CHECK(failure.path == "/tmp/rec/root/db/db.lck");
    }
    SECTION("target not found, with the target")
    {
        const OperationFailure failure = classifyFixture("fail-target-not-found.raw");
        CHECK(failure.kind == Kind::TargetNotFound);
        CHECK(failure.packages == QStringList { "no-such-package" });
    }
    SECTION("unsatisfiable dependency, once although pacman names it twice")
    {
        const OperationFailure failure = classifyFixture("fail-unsatisfied-deps.raw");
        CHECK(failure.kind == Kind::UnsatisfiedDependencies);
        CHECK(failure.packages == QStringList { "missing-lib>=2 (required by needs-missing)" });
    }
    SECTION("conflicting files, with package and path")
    {
        const OperationFailure failure = classifyFixture("fail-conflicting-files.raw");
        CHECK(failure.kind == Kind::ConflictingFiles);
        REQUIRE(failure.files.size() == 1);
        CHECK(failure.files.first().package == "clash");
        CHECK(failure.files.first().path == "/tmp/rec/root/usr/share/clash/file");
        CHECK(failure.files.first().owner.isEmpty());
        CHECK(failure.packages == QStringList { "clash" });
    }
    SECTION("a database that cannot be downloaded")
    {
        const OperationFailure failure = classifyFixture("fail-download-failed.raw");
        CHECK(failure.kind == Kind::DownloadFailed);
        CHECK(failure.packages == QStringList { "test.db" });
    }
    SECTION("signature of unknown trust, with the package")
    {
        const OperationFailure failure = classifyFixture("fail-signature-unknown-trust.raw");
        CHECK(failure.kind == Kind::SignatureProblem);
        CHECK(failure.packages == QStringList { "hello" });
    }
    SECTION("a missing keyring wins over the signature error it causes")
    {
        const QStringList lines = fixtureLines("fail-keyring-missing.raw");
        CHECK(lines.join('\n').contains("is unknown trust"));
        CHECK(OperationFailures::classify(lines, 1).kind == Kind::KeyringNotSetUp);
    }
}

TEST_CASE("Keyring and signature messages", "[operation_failure]")
{
    CHECK(kindOf({ "error: keyring is not writable", "error: required key missing from keyring" })
          == Kind::KeyringNotSetUp);
    CHECK(kindOf({ "warning: Public keyring not found; have you run 'pacman-key --init'?" }) == Kind::KeyringNotSetUp);

    const OperationFailure marginal = OperationFailures::classify(
        { "error: linux-firmware: signature from \"Some Packager <p@archlinux.org>\" is marginal trust",
          ":: File /var/cache/pacman/pkg/linux-firmware-1-1-any.pkg.tar.zst is corrupted (invalid or corrupted "
          "package (PGP signature)).",
          "error: failed to commit transaction (invalid or corrupted package (PGP signature))" },
        1);
    CHECK(marginal.kind == Kind::SignatureProblem);
    CHECK(marginal.packages == QStringList { "linux-firmware" });

    CHECK(kindOf({ "error: key \"ABCDEF0123456789\" could not be looked up remotely" }) == Kind::SignatureProblem);
    CHECK(kindOf({ "error: foo: key \"ABCDEF0123456789\" is unknown" }) == Kind::SignatureProblem);
    CHECK(kindOf({ "error: failed to commit transaction (invalid or corrupted package (PGP signature))" })
          == Kind::SignatureProblem);
    CHECK(kindOf({ "error: required key missing from keyring" }) == Kind::SignatureProblem);
}

TEST_CASE("Download messages", "[operation_failure]")
{
    const OperationFailure failure = OperationFailures::classify(
        { "error: failed retrieving file 'vlc-3.0.21-1-x86_64.pkg.tar.zst' from mirror.example.org : The requested "
          "URL returned error: 404",
          "error: failed retrieving file 'vlc-3.0.21-1-x86_64.pkg.tar.zst' from other.example.org : The requested "
          "URL returned error: 404",
          "warning: failed to retrieve some files",
          "error: failed to commit transaction (failed to retrieve some files)" },
        1);
    CHECK(failure.kind == Kind::DownloadFailed);
    CHECK(failure.packages == QStringList { "vlc-3.0.21-1-x86_64.pkg.tar.zst" });

    CHECK(kindOf({ "error: failed to synchronize all databases (unexpected error)" }) == Kind::DownloadFailed);
    // No signature data: the mirror sent something else (an error page).
    CHECK(kindOf({ "error: GPGME error: No data",
                   "error: failed to synchronize all databases (invalid or corrupted database (PGP signature))" })
          == Kind::DownloadFailed);
}

TEST_CASE("Dependency, conflict and disk space messages", "[operation_failure]")
{
    const OperationFailure breaks
        = OperationFailures::classify({ "error: failed to prepare transaction (could not satisfy dependencies)",
                                        ":: removing qt6-base breaks dependency 'qt6-base' required by kate",
                                        ":: removing qt6-base breaks dependency 'qt6-base' required by vlc" },
                                      1);
    CHECK(breaks.kind == Kind::BreaksDependency);
    CHECK(breaks.packages == QStringList { "kate", "vlc" });

    const OperationFailure conflicts
        = OperationFailures::classify({ "looking for conflicting packages...",
                                        ":: pipewire-pulse and pulseaudio are in conflict. Remove pulseaudio? [y/N]",
                                        "error: unresolvable package conflicts detected",
                                        "error: failed to prepare transaction (conflicting dependencies)",
                                        ":: pipewire-pulse and pulseaudio are in conflict" },
                                      1);
    CHECK(conflicts.kind == Kind::PackageConflicts);
    CHECK(conflicts.packages == QStringList { "pipewire-pulse", "pulseaudio" });

    const OperationFailure owned = OperationFailures::classify(
        { "error: failed to commit transaction (conflicting files)",
          "python-foo: /usr/lib/python3.14/site-packages/foo/__init__.py exists in filesystem (owned by python-bar)",
          "Errors occurred, no packages were upgraded." },
        1);
    CHECK(owned.kind == Kind::ConflictingFiles);
    REQUIRE(owned.files.size() == 1);
    CHECK(owned.files.first().owner == "python-bar");

    // The helper's result repeats the output's last lines.
    const QString line = QStringLiteral("foo: /usr/bin/foo exists in filesystem");
    CHECK(OperationFailures::classify({ line, line }, 1).files.size() == 1);

    const OperationFailure disk
        = OperationFailures::classify({ "error: Partition /var too full: 63448 blocks needed, 1204 blocks free",
                                        "error: not enough free disk space",
                                        "error: failed to commit transaction (not enough free disk space)" },
                                      1);
    CHECK(disk.kind == Kind::NotEnoughDiskSpace);
    CHECK(disk.path == "/var");
}

TEST_CASE("Precedence, cancellation, limits and unknown failures", "[operation_failure]")
{
    CHECK(kindOf({ "error: failed to init transaction (unable to lock database)", "error: target not found: foo" })
          == Kind::DatabaseLocked);
    CHECK(kindOf({ "interrupted", "Operation cancelled" }) == Kind::Cancelled);
    CHECK(kindOf({ "Operation cancelled by user", "error: target not found: foo" }) == Kind::Cancelled);
    CHECK(kindOf({ "error: something pacman has never said", "pacman exited with code 1" }) == Kind::Unknown);
    CHECK(OperationFailures::classify({ }, -1).kind == Kind::Unknown);

    QStringList many;
    for (int i = 0; i < 30; ++i)
    {
        many << QStringLiteral("pkg: /usr/share/pkg/file%1 exists in filesystem").arg(i);
    }
    const OperationFailure failure = OperationFailures::classify(many, 1);
    CHECK(failure.kind == Kind::ConflictingFiles);
    CHECK(failure.files.size() == OperationFailure::maxDetails);
    CHECK(failure.moreFiles == 30 - OperationFailure::maxDetails);
    CHECK(failure.packages == QStringList { "pkg" });
}
