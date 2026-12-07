#include "../src/core/srcinfo.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

// Shape of a real split VCS package (mesa-git style), as printed by
// `makepkg --printsrcinfo`.
const QString SplitSrcInfo = QStringLiteral(R"(pkgbase = mesa-git
	pkgdesc = an open-source implementation of the OpenGL specification, git version
	pkgver = 24.3.0_devel.196011.b3dd2a8b6d1
	pkgrel = 2
	epoch = 1
	url = https://www.mesa3d.org
	arch = x86_64
	license = MIT
	checkdepends = python-pytest
	makedepends = git
	makedepends = meson>=1.4.0
	makedepends = glslang
	depends = libdrm
	depends = libxshmfence
	depends = llvm-libs>=18
	optdepends = opengl-man-pages: for the OpenGL API man pages
	provides = mesa=24.3.0
	provides = opengl-driver
	conflicts = mesa
	source = mesa::git+https://gitlab.freedesktop.org/mesa/mesa.git#branch=main
	sha256sums = SKIP

pkgname = mesa-git

pkgname = mesa-docs-git
	pkgdesc = Mesa documentation
	arch = any
	depends = 
	provides = mesa-docs
)");

// Binary package with arch-specific arrays (like many *-bin packages).
const QString ArchSpecificSrcInfo = QStringLiteral(R"(pkgbase = example-bin
	pkgdesc = Example proprietary app
	pkgver = 3.1.4
	pkgrel = 1
	arch = x86_64
	arch = aarch64
	depends = gtk3
	depends = nss
	depends_x86_64 = lib32-glibc
	depends_aarch64 = aarch64-only-lib
	makedepends_x86_64 = patchelf
	source_x86_64 = https://example.org/example-x86_64.tar.gz
	sha256sums_x86_64 = 0000

pkgname = example-bin
)");

}  // namespace

TEST_CASE("parseSrcInfo reads a split package with inheritance and overrides", "[srcinfo]")
{
    const SrcInfoParseResult result = parseSrcInfo(SplitSrcInfo);
    REQUIRE(result.ok);
    const SrcInfo& info = result.srcinfo;

    REQUIRE(info.pkgbase == "mesa-git");
    REQUIRE(info.value("pkgver") == "24.3.0_devel.196011.b3dd2a8b6d1");
    REQUIRE(info.fullVersion() == "1:24.3.0_devel.196011.b3dd2a8b6d1-2");
    REQUIRE(info.packages.size() == 2);

    const SrcInfoPackage* mesa = info.package("mesa-git");
    REQUIRE(mesa != nullptr);
    REQUIRE(mesa->values("depends", "x86_64") == QStringList { "libdrm", "libxshmfence", "llvm-libs>=18" });
    REQUIRE(mesa->value("pkgdesc").startsWith("an open-source"));
    REQUIRE(mesa->supportsArch("x86_64"));

    const SrcInfoPackage* docs = info.package("mesa-docs-git");
    REQUIRE(docs != nullptr);
    REQUIRE(docs->values("depends", "x86_64").isEmpty());  // "depends =" cleared the inherited list
    REQUIRE(docs->value("pkgdesc") == "Mesa documentation");
    REQUIRE(docs->values("provides", { }) == QStringList { "mesa-docs" });
    REQUIRE(docs->values("conflicts", { }) == QStringList { "mesa" });  // inherited
    REQUIRE(docs->supportsArch("x86_64"));  // arch = any

    REQUIRE(info.buildDependencies("x86_64")
            == QStringList {
                "libdrm", "libxshmfence", "llvm-libs>=18", "git", "meson>=1.4.0", "glslang", "python-pytest" });
}

TEST_CASE("parseSrcInfo keeps arch-specific arrays separate", "[srcinfo]")
{
    const SrcInfoParseResult result = parseSrcInfo(ArchSpecificSrcInfo);
    REQUIRE(result.ok);
    const SrcInfo& info = result.srcinfo;
    const SrcInfoPackage* pkg = info.package("example-bin");
    REQUIRE(pkg != nullptr);

    REQUIRE(info.fullVersion() == "3.1.4-1");
    REQUIRE(pkg->values("depends", "x86_64") == QStringList { "gtk3", "nss", "lib32-glibc" });
    REQUIRE(pkg->values("depends", "aarch64") == QStringList { "gtk3", "nss", "aarch64-only-lib" });
    REQUIRE(pkg->values("depends", { }) == QStringList { "gtk3", "nss" });
    REQUIRE(info.buildDependencies("x86_64") == QStringList { "gtk3", "nss", "lib32-glibc", "patchelf" });
    REQUIRE(info.buildDependencies("aarch64") == QStringList { "gtk3", "nss", "aarch64-only-lib" });
    REQUIRE_FALSE(pkg->supportsArch("riscv64"));
}

TEST_CASE("SrcInfo::packageSatisfying matches names and provides", "[srcinfo]")
{
    const SrcInfo info = parseSrcInfo(SplitSrcInfo).srcinfo;

    REQUIRE(info.packageSatisfying("mesa-git")->name == "mesa-git");
    REQUIRE(info.packageSatisfying("mesa-git>=1:24")->name == "mesa-git");
    REQUIRE(info.packageSatisfying("opengl-driver")->name == "mesa-git");
    REQUIRE(info.packageSatisfying("mesa>=24")->name == "mesa-git");
    REQUIRE(info.packageSatisfying("mesa>=25") == nullptr);
    REQUIRE(info.packageSatisfying("mesa-docs")->name == "mesa-docs-git");
    REQUIRE(info.packageSatisfying("unrelated") == nullptr);
}

TEST_CASE("parseSrcInfo rejects malformed input", "[srcinfo]")
{
    REQUIRE_FALSE(parseSrcInfo("").ok);
    REQUIRE_FALSE(parseSrcInfo("pkgname = foo\n").ok);
    REQUIRE_FALSE(parseSrcInfo("\tpkgver = 1\npkgbase = foo\n").ok);
    REQUIRE_FALSE(parseSrcInfo("pkgbase = foo\n\tpkgver = 1\n\tpkgrel = 1\n").ok);  // no pkgname
    REQUIRE_FALSE(parseSrcInfo("pkgbase = foo\n\tpkgrel = 1\npkgname = foo\n").ok);  // no pkgver
    REQUIRE_FALSE(parseSrcInfo("pkgbase = foo\n\tgarbage line\n").ok);
    REQUIRE_FALSE(parseSrcInfo("pkgbase = foo\npkgbase = bar\n").ok);

    const SrcInfoParseResult ok = parseSrcInfo("# Generated by makepkg\npkgbase = foo\n\tpkgver = 1\n\tpkgrel = 1\n"
                                               "\tepoch = 0\npkgname = foo\n");
    REQUIRE(ok.ok);
    REQUIRE(ok.srcinfo.fullVersion() == "1-1");  // epoch 0 is not shown
}

TEST_CASE("parseDependency and dependencyName strip constraints", "[srcinfo]")
{
    REQUIRE(dependencyName("foo") == "foo");
    REQUIRE(dependencyName("foo>=1.2") == "foo");
    REQUIRE(dependencyName("foo=1") == "foo");
    REQUIRE(dependencyName("foo<2") == "foo");
    REQUIRE(dependencyName("foo<=2") == "foo");
    REQUIRE(dependencyName("foo>2") == "foo");
    REQUIRE(dependencyName("libfoo.so=1-64") == "libfoo.so");
    REQUIRE(dependencyName("java-runtime") == "java-runtime");
    REQUIRE(dependencyName("gtk3: for the GUI") == "gtk3");
    REQUIRE(dependencyName("  python-foo  ") == "python-foo");

    const Dependency d = parseDependency("bar>=1:2.0-3");
    REQUIRE(d.name == "bar");
    REQUIRE(d.op == ">=");
    REQUIRE(d.version == "1:2.0-3");

    REQUIRE(parseDependency("x<3").op == "<");
    REQUIRE(parseDependency("x=3").op == "=");
    REQUIRE(parseDependency("x").op.isEmpty());
}

TEST_CASE("satisfiesDependency compares versions like libalpm", "[srcinfo]")
{
    REQUIRE(satisfiesDependency("foo", "foo", ""));
    REQUIRE_FALSE(satisfiesDependency("foo", "bar", "1"));
    REQUIRE(satisfiesDependency("foo>=1.2", "foo", "1.2-1"));
    REQUIRE(satisfiesDependency("foo>=1.2", "foo", "1.10-1"));
    REQUIRE_FALSE(satisfiesDependency("foo>=1.2", "foo", "1.1-9"));
    REQUIRE(satisfiesDependency("foo=1.2", "foo", "1.2-7"));  // no pkgrel in the constraint
    REQUIRE_FALSE(satisfiesDependency("foo=1.2-1", "foo", "1.2-7"));
    REQUIRE(satisfiesDependency("foo<2", "foo", "1:1.0-1") == false);  // epoch makes it newer
    REQUIRE(satisfiesDependency("foo>1", "foo", "1.0.1-1"));
    REQUIRE_FALSE(satisfiesDependency("foo>=1", "foo", ""));  // unversioned provide
}
