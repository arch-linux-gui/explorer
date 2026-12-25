#include "../src/core/aur_build_job.h"
#include "test_app.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

namespace
{

const char* FakeGit = R"SH(#!/bin/bash
d="$(dirname "$0")"
echo "git $*" >> "$d/log"
if [ -e "$d/fail-git" ]; then echo "fatal: simulated failure" >&2; exit 128; fi
case "$1" in
  clone)
    dir="${@: -1}"
    mkdir -p "$dir/.git"
    if [ ! -e "$d/empty-repo" ]; then
      cp "$d/PKGBUILD.src" "$dir/PKGBUILD"
      [ -e "$d/no-srcinfo" ] || cp "$d/SRCINFO" "$dir/.SRCINFO"
      [ -d "$d/keys" ] && cp -r "$d/keys" "$dir/keys"
    fi
    echo 1111 > "$dir/.git/HEAD_ID"
    echo "Cloning into '$dir'..." >&2 ;;
  -C)
    dir="$2"; shift 2
    case "$1" in
      rev-parse) cat "$dir/.git/HEAD_ID" ;;
      pull)
        if [ -e "$d/upstream-changed" ]; then
          echo 2222 > "$dir/.git/HEAD_ID"; echo "# updated" >> "$dir/PKGBUILD"
        fi
        echo "Already up to date." ;;
      diff) echo "diff --git a/PKGBUILD b/PKGBUILD $2..$3 [$4]" ;;
    esac ;;
esac
)SH";

const char* FakeMakepkg = R"SH(#!/bin/bash
d="$(dirname "$0")"
echo "makepkg $PWD $*" >> "$d/log"
case "$1" in
  --printsrcinfo) echo "must not source the PKGBUILD" >&2; exit 1 ;;
  --noconfirm)
    if [ -e "$d/fail-build" ]; then echo "==> ERROR: A failure occurred in build()." >&2; exit 4; fi
    if [ -e "$d/slow-build" ]; then sleep 30; fi
    echo "==> Making package: foo 1.0-1"
    touch "$PWD/foo-1.0-1-x86_64.pkg.tar.zst" ;;
  --packagelist)
    echo "$PWD/foo-1.0-1-x86_64.pkg.tar.zst"
    echo "$PWD/foo-docs-1.0-1-any.pkg.tar.zst" ;;
esac
)SH";

// A keyring is a file of fingerprints. An .asc "key" holds its fingerprint.
// A keyserver has every key if "$d/keyserver-<name>" exists (name: the
// --keyserver value with / and : removed, or "default").
const char* FakeGpg = R"SH(#!/bin/bash
d="$(dirname "$0")"
echo "gpg $*" >> "$d/log"
touch "$d/keyring"
keyserver=default
while [ "$1" != "--" ]; do
  case "$1" in
    --keyserver) keyserver="${2//[\/:]/}"; shift ;;
    --list-keys|--import|--recv-keys) mode="$1" ;;
  esac
  shift
done
shift
rc=0
case "$mode" in
  --list-keys)
    for k in "$@"; do
      if grep -qx "$k" "$d/keyring"; then printf 'pub:-:255:22:%s:1::::::scESC:\nfpr:::::::::%s:\n' "${k: -16}" "$k"
      else echo "gpg: error reading key: No public key" >&2; rc=2; fi
    done ;;
  --import)
    for f in "$@"; do cat "$f" >> "$d/keyring"; echo "gpg: key imported" >&2; done ;;
  --recv-keys)
    if [ -e "$d/keyserver-$keyserver" ]; then printf '%s\n' "$@" >> "$d/keyring"
    else echo "gpg: keyserver receive failed: No data" >&2; rc=2; fi ;;
esac
exit $rc
)SH";

const char* KeyA = "E1096BCBFF6D418796DE78515384CE82BA52C83A";
const char* KeyB = "0123456789ABCDEF0123456789ABCDEF01234567";

const char* SrcInfoText = "pkgbase = foo\n\tpkgver = 1.0\n\tpkgrel = 1\n\tarch = x86_64\n\tdepends = glibc\n"
                          "\npkgname = foo\n\npkgname = foo-docs\n\tarch = any\n";

class FakeTools
{
public:
    FakeTools()
    {
        write("git", FakeGit, true);
        write("makepkg", FakeMakepkg, true);
        write("gpg", FakeGpg, true);
        write("SRCINFO", SrcInfoText);
        write("PKGBUILD.src", "pkgname=(foo foo-docs)\npkgver=1.0\n");
    }

    void write(const QString& name, const QByteArray& data, bool executable = false) const
    {
        QFile file(path(name));
        REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(data);
        file.close();
        if (executable)
        {
            file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
    }

    void touch(const QString& name) const { write(name, { }); }

    [[nodiscard]] QString path(const QString& name) const { return m_dir.path() + '/' + name; }

    [[nodiscard]] QStringList log() const
    {
        QFile file(path("log"));
        if (!file.open(QIODevice::ReadOnly))
        {
            return { };
        }
        return QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts);
    }

    [[nodiscard]] AurBuildJobConfig config() const
    {
        AurBuildJobConfig config;
        config.gitProgram = path("git");
        config.makepkgProgram = path("makepkg");
        config.gpgProgram = path("gpg");
        config.keyservers = QStringList { QString(), "hkps://keys.example.org" };
        config.cacheRoot = path("cache/aur");
        config.aurUrl = "https://aur.example.org";
        config.runningAsRoot = [] { return false; };
        return config;
    }

private:
    QTemporaryDir m_dir;
};  // namespace

// Records everything a job emits.
struct JobRecorder
{
    explicit JobRecorder(AurBuildJob& job)
    {
        QObject::connect(&job, &AurBuildJob::stageChanged, &job, [this](AurBuildJob::Stage s) { stages.append(s); });
        QObject::connect(&job, &AurBuildJob::outputLine, &job, [this](const QString& l) { lines.append(l); });
        QObject::connect(&job,
                         &AurBuildJob::reviewRequested,
                         &job,
                         [this](const QString& pkgbuild, const QString& d)
                         {
                             reviewed = true;
                             pkgbuildText = pkgbuild;
                             diff = d;
                         });
        QObject::connect(&job, &AurBuildJob::finished, &job, [this](const QStringList& f) { files = f, done = true; });
        QObject::connect(&job,
                         &AurBuildJob::failed,
                         &job,
                         [this](const QString& m)
                         {
                             error = m;
                             done = true;
                         });
        QObject::connect(&job, &AurBuildJob::cancelled, &job, [this]() { wasCancelled = true; });
    }

    QVector<AurBuildJob::Stage> stages;
    QStringList lines;
    bool reviewed = false;
    QString pkgbuildText;
    QString diff;
    QStringList files;
    QString error;
    bool done = false;
    bool wasCancelled = false;
};

QStringList matching(const QStringList& log, const QString& needle)
{
    QStringList result;
    for (const auto& line : log)
    {
        if (line.contains(needle))
        {
            result.append(line);
        }
    }
    return result;
}

void runToReview(AurBuildJob& job, JobRecorder& rec)
{
    job.start();
    REQUIRE(TestApp::waitFor([&] { return rec.reviewed || rec.done; }));
    REQUIRE(rec.error.isEmpty());
    REQUIRE(job.stage() == AurBuildJob::Stage::AwaitingReview);
}

}  // namespace

TEST_CASE("AurBuildJob clones, waits for review, then builds", "[aur_build_job]")
{
    TestApp::ensure();
    FakeTools tools;
    AurBuildJob job("foo", tools.config());
    JobRecorder rec(job);

    REQUIRE(job.buildDirectory() == tools.path("cache/aur/foo"));
    job.continueBuild();  // before start: ignored
    REQUIRE(job.stage() == AurBuildJob::Stage::Idle);

    runToReview(job, rec);
    REQUIRE(rec.pkgbuildText.contains("pkgname=(foo foo-docs)"));
    REQUIRE(rec.diff.isEmpty());
    REQUIRE(job.srcinfo().pkgbase == "foo");
    REQUIRE(job.srcinfo().packages.size() == 2);
    REQUIRE(rec.lines.contains(QString("Cloning into '%1'...").arg(tools.path("cache/aur/foo"))));

    REQUIRE(matching(tools.log(), "git clone")
            == QStringList { "git clone --depth=1 -- https://aur.example.org/foo.git " + tools.path("cache/aur/foo") });
    // .SRCINFO is read from the clone: nothing from the AUR runs before review.
    REQUIRE(matching(tools.log(), "makepkg").isEmpty());

    // Nothing is built while the review is pending.
    TestApp::waitFor([] { return false; }, 200);
    REQUIRE(matching(tools.log(), "--noconfirm").isEmpty());
    REQUIRE(job.stage() == AurBuildJob::Stage::AwaitingReview);

    job.continueBuild();
    REQUIRE(TestApp::waitFor([&] { return rec.done; }));
    REQUIRE(rec.error.isEmpty());
    REQUIRE(rec.files == QStringList { tools.path("cache/aur/foo/foo-1.0-1-x86_64.pkg.tar.zst") });
    REQUIRE(rec.lines.contains("==> Making package: foo 1.0-1"));

    REQUIRE(rec.stages
            == QVector<AurBuildJob::Stage> { AurBuildJob::Stage::Fetching,
                                             AurBuildJob::Stage::ReadingSrcInfo,
                                             AurBuildJob::Stage::AwaitingReview,
                                             AurBuildJob::Stage::Building,
                                             AurBuildJob::Stage::ListingPackages,
                                             AurBuildJob::Stage::Finished });

    const QStringList makepkgCalls = matching(tools.log(), "makepkg");
    REQUIRE(makepkgCalls.size() == 2);
    REQUIRE(makepkgCalls[0] == "makepkg " + tools.path("cache/aur/foo") + " --noconfirm");
    REQUIRE(makepkgCalls[1] == "makepkg " + tools.path("cache/aur/foo") + " --packagelist");
    REQUIRE(matching(tools.log(), " -s").isEmpty());
}

TEST_CASE("AurBuildJob caches clones in a path without spaces", "[aur_build_job]")
{
    TestApp::ensure();
    // main() sets this organization name; CacheLocation would include it.
    const QString organization = QCoreApplication::organizationName();
    QCoreApplication::setOrganizationName("Arch Linux GUI");
    const QString root = AurBuildJob::defaultCacheRoot();
    const QString dir = AurBuildJob("foo").buildDirectory();
    QCoreApplication::setOrganizationName(organization);

    REQUIRE(root.endsWith("/explorer/aur"));
    REQUIRE_FALSE(root.contains("Arch Linux GUI"));
    REQUIRE(dir == root + "/foo");
}

TEST_CASE("AurBuildJob pulls an existing clone and shows the diff", "[aur_build_job]")
{
    TestApp::ensure();
    FakeTools tools;
    {
        AurBuildJob first("foo", tools.config());
        JobRecorder rec(first);
        runToReview(first, rec);
        first.cancel();
    }

    SECTION("upstream changed")
    {
        tools.touch("upstream-changed");
        AurBuildJob job("foo", tools.config());
        JobRecorder rec(job);
        runToReview(job, rec);

        REQUIRE(rec.diff.trimmed() == "diff --git a/PKGBUILD b/PKGBUILD 1111..2222 [--]");
        REQUIRE(rec.pkgbuildText.contains("# updated"));
        REQUIRE(matching(tools.log(), "git clone").size() == 1);
        const QString dir = tools.path("cache/aur/foo");
        REQUIRE(matching(tools.log(), "git -C " + dir + " pull --ff-only").size() == 1);
        REQUIRE(matching(tools.log(), "git -C " + dir + " diff 1111 2222 --").size() == 1);
    }
    SECTION("nothing changed")
    {
        AurBuildJob job("foo", tools.config());
        JobRecorder rec(job);
        runToReview(job, rec);
        REQUIRE(rec.diff.isEmpty());
        REQUIRE(matching(tools.log(), " diff ").isEmpty());
    }
}

TEST_CASE("AurBuildJob propagates failures", "[aur_build_job]")
{
    TestApp::ensure();
    FakeTools tools;

    SECTION("makepkg build fails")
    {
        tools.touch("fail-build");
        AurBuildJob job("foo", tools.config());
        JobRecorder rec(job);
        runToReview(job, rec);
        job.continueBuild();
        REQUIRE(TestApp::waitFor([&] { return rec.done; }));
        REQUIRE(rec.error.contains("exited with code 4"));
        REQUIRE(rec.files.isEmpty());
        REQUIRE(job.stage() == AurBuildJob::Stage::Failed);
        REQUIRE(rec.lines.contains("==> ERROR: A failure occurred in build()."));
        REQUIRE(matching(tools.log(), "--packagelist").isEmpty());
    }
    SECTION("git fails")
    {
        tools.touch("fail-git");
        AurBuildJob job("foo", tools.config());
        JobRecorder rec(job);
        job.start();
        REQUIRE(TestApp::waitFor([&] { return rec.done; }));
        REQUIRE_FALSE(rec.reviewed);
        REQUIRE(rec.error.contains("exited with code 128"));
        REQUIRE(rec.lines.contains("fatal: simulated failure"));
    }
    SECTION("package not in the AUR (empty clone)")
    {
        tools.touch("empty-repo");
        AurBuildJob job("nonexistent", tools.config());
        JobRecorder rec(job);
        job.start();
        REQUIRE(TestApp::waitFor([&] { return rec.done; }));
        REQUIRE(rec.error.contains("not found"));
        REQUIRE_FALSE(QFileInfo::exists(job.buildDirectory()));
    }
    SECTION("bad .SRCINFO")
    {
        tools.write("SRCINFO", "garbage\n");
        AurBuildJob job("foo", tools.config());
        JobRecorder rec(job);
        job.start();
        REQUIRE(TestApp::waitFor([&] { return rec.done; }));
        REQUIRE_FALSE(rec.reviewed);
        REQUIRE_FALSE(rec.error.isEmpty());
    }
    SECTION("no .SRCINFO in the clone")
    {
        tools.touch("no-srcinfo");
        AurBuildJob job("foo", tools.config());
        JobRecorder rec(job);
        job.start();
        REQUIRE(TestApp::waitFor([&] { return rec.done; }));
        REQUIRE_FALSE(rec.reviewed);
        REQUIRE(rec.error.contains(".SRCINFO"));
        REQUIRE(tools.log().filter("makepkg").isEmpty());
    }
    SECTION("program missing")
    {
        AurBuildJobConfig config = tools.config();
        config.gitProgram = tools.path("no-such-git");
        AurBuildJob job("foo", config);
        JobRecorder rec(job);
        job.start();
        REQUIRE(TestApp::waitFor([&] { return rec.done; }));
        REQUIRE(rec.error.contains("Could not run"));
    }
    SECTION("running as root never reaches git")
    {
        AurBuildJobConfig config = tools.config();
        config.runningAsRoot = [] { return true; };
        AurBuildJob job("foo", config);
        JobRecorder rec(job);
        job.start();
        REQUIRE_FALSE(rec.done);  // reported asynchronously
        REQUIRE(TestApp::waitFor([&] { return rec.done; }));
        REQUIRE(rec.error.contains("never built as root"));
        REQUIRE(tools.log().isEmpty());
    }
    SECTION("invalid pkgbase never reaches git")
    {
        for (const QString& bad : { QString("../evil"), QString("-oops"), QString("a/b"), QString("") })
        {
            AurBuildJob job(bad, tools.config());
            JobRecorder rec(job);
            job.start();
            REQUIRE_FALSE(rec.done);  // reported asynchronously
            REQUIRE(TestApp::waitFor([&] { return rec.done; }));
            REQUIRE(rec.error.contains("Invalid"));
        }
        REQUIRE(tools.log().isEmpty());
    }
}

TEST_CASE("AurBuildJob can be cancelled", "[aur_build_job]")
{
    TestApp::ensure();
    FakeTools tools;

    SECTION("during review")
    {
        AurBuildJob job("foo", tools.config());
        JobRecorder rec(job);
        runToReview(job, rec);
        job.cancel();
        REQUIRE(rec.wasCancelled);
        REQUIRE(job.stage() == AurBuildJob::Stage::Cancelled);
        job.continueBuild();  // too late: ignored
        TestApp::waitFor([] { return false; }, 200);
        REQUIRE(matching(tools.log(), "--noconfirm").isEmpty());
        REQUIRE_FALSE(rec.done);
    }
    SECTION("during the build")
    {
        tools.touch("slow-build");
        AurBuildJob job("foo", tools.config());
        JobRecorder rec(job);
        runToReview(job, rec);
        job.continueBuild();
        REQUIRE(TestApp::waitFor([&] { return !matching(tools.log(), "--noconfirm").isEmpty(); }));
        job.cancel();
        REQUIRE(rec.wasCancelled);
        TestApp::waitFor([] { return false; }, 300);
        REQUIRE_FALSE(rec.done);
        REQUIRE(job.stage() == AurBuildJob::Stage::Cancelled);
        REQUIRE(matching(tools.log(), "--packagelist").isEmpty());
    }
}

namespace
{

// foo with validpgpkeys (spotify's shape: one key, shipped in keys/pgp).
void useSignedSources(const FakeTools& tools, const QStringList& validpgpkeys)
{
    QString text = "pkgbase = foo\n\tpkgver = 1.0\n\tpkgrel = 1\n\tarch = x86_64\n";
    for (const auto& key : validpgpkeys)
    {
        text += "\tvalidpgpkeys = " + key + '\n';
    }
    text += "\npkgname = foo\n";
    tools.write("SRCINFO", text.toUtf8());
}

void shipKeyFile(const FakeTools& tools, const QString& fileName, const QString& fingerprint)
{
    REQUIRE(QDir().mkpath(tools.path("keys/pgp")));
    tools.write("keys/pgp/" + fileName, (fingerprint + '\n').toUtf8());
}

void buildAfterReview(AurBuildJob& job, JobRecorder& rec)
{
    runToReview(job, rec);
    job.continueBuild();
    REQUIRE(TestApp::waitFor([&] { return rec.done; }));
}

}  // namespace

TEST_CASE("AurBuildJob imports validpgpkeys from the clone's keys/pgp before makepkg", "[aur_build_job]")
{
    TestApp::ensure();
    FakeTools tools;
    useSignedSources(tools, { KeyA });
    shipKeyFile(tools, QString(KeyA) + ".asc", KeyA);
    // Not a listed key: never imported.
    shipKeyFile(tools, QString(KeyB) + ".asc", KeyB);
    AurBuildJob job("foo", tools.config());
    JobRecorder rec(job);

    buildAfterReview(job, rec);
    REQUIRE(rec.error.isEmpty());

    const QString dir = tools.path("cache/aur/foo");
    const QStringList gpgCalls = matching(tools.log(), "gpg ");
    REQUIRE(gpgCalls
            == QStringList { QString("gpg --batch --with-colons --list-keys -- %1").arg(KeyA),
                             QString("gpg --batch --import -- %1/keys/pgp/%2.asc").arg(dir, KeyA),
                             QString("gpg --batch --with-colons --list-keys -- %1").arg(KeyA) });
    // The keys are in place before makepkg runs.
    const QStringList log = tools.log();
    REQUIRE(log.indexOf(gpgCalls.last()) < log.indexOf("makepkg " + dir + " --noconfirm"));
    REQUIRE(rec.stages.contains(AurBuildJob::Stage::ImportingKeys));
    REQUIRE(rec.stages.indexOf(AurBuildJob::Stage::ImportingKeys)
            == rec.stages.indexOf(AurBuildJob::Stage::Building) - 1);
    REQUIRE(rec.files == QStringList { dir + "/foo-1.0-1-x86_64.pkg.tar.zst" });
}

TEST_CASE("AurBuildJob doesn't import keys already in the keyring", "[aur_build_job]")
{
    TestApp::ensure();
    FakeTools tools;
    useSignedSources(tools, { QString(KeyA).toLower() });
    tools.write("keyring", QByteArray(KeyA) + '\n');
    AurBuildJob job("foo", tools.config());
    JobRecorder rec(job);

    buildAfterReview(job, rec);
    REQUIRE(rec.error.isEmpty());
    // Lower case in the PKGBUILD, upper case to gpg.
    REQUIRE(matching(tools.log(), "gpg ")
            == QStringList { QString("gpg --batch --with-colons --list-keys -- %1").arg(KeyA) });
    REQUIRE(matching(tools.log(), "--noconfirm").size() == 1);
}

TEST_CASE("AurBuildJob receives keys without a key file from the keyservers in turn", "[aur_build_job]")
{
    TestApp::ensure();
    FakeTools tools;
    useSignedSources(tools, { KeyA, KeyB });
    shipKeyFile(tools, QString(KeyA).toLower() + ".asc", KeyA);
    tools.touch("keyserver-hkpskeys.example.org");
    AurBuildJob job("foo", tools.config());
    JobRecorder rec(job);

    buildAfterReview(job, rec);
    REQUIRE(rec.error.isEmpty());

    const QString dir = tools.path("cache/aur/foo");
    const QString list = QString("gpg --batch --with-colons --list-keys -- %1 %2").arg(KeyA, KeyB);
    REQUIRE(matching(tools.log(), "gpg ")
            == QStringList { list,
                             QString("gpg --batch --import -- %1/keys/pgp/%2.asc").arg(dir, QString(KeyA).toLower()),
                             list,
                             QString("gpg --batch --recv-keys -- %1").arg(KeyB),
                             list,
                             QString("gpg --batch --keyserver hkps://keys.example.org --recv-keys -- %1").arg(KeyB),
                             list });
    REQUIRE(matching(tools.log(), "--noconfirm").size() == 1);
}

TEST_CASE("AurBuildJob fails before makepkg when a key can't be imported", "[aur_build_job]")
{
    TestApp::ensure();
    FakeTools tools;
    useSignedSources(tools, { KeyA });
    AurBuildJob job("foo", tools.config());
    JobRecorder rec(job);

    buildAfterReview(job, rec);
    REQUIRE(job.stage() == AurBuildJob::Stage::Failed);
    REQUIRE(rec.error.contains(KeyA));
    REQUIRE(rec.error.contains(QString("gpg --recv-keys %1").arg(KeyA)));
    REQUIRE(matching(tools.log(), "--recv-keys").size() == 2);
    REQUIRE(matching(tools.log(), "makepkg").isEmpty());
    REQUIRE_FALSE(rec.stages.contains(AurBuildJob::Stage::Building));
}

TEST_CASE("AurBuildJob passes no invalid validpgpkeys entry to gpg", "[aur_build_job]")
{
    TestApp::ensure();
    FakeTools tools;
    useSignedSources(tools, { "--homedir=/tmp/x", "5384CE82BA52C83A" });
    AurBuildJob job("foo", tools.config());
    JobRecorder rec(job);

    buildAfterReview(job, rec);
    REQUIRE(rec.error.isEmpty());
    REQUIRE(matching(tools.log(), "gpg ").isEmpty());
    REQUIRE(matching(rec.lines, "not a full key fingerprint").size() == 2);
    REQUIRE_FALSE(rec.stages.contains(AurBuildJob::Stage::ImportingKeys));
}
