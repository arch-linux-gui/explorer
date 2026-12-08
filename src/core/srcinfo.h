#ifndef SRCINFO_H
#define SRCINFO_H

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

/**
 * @brief Parsed `.SRCINFO` (the output of `makepkg --printsrcinfo`).
 *
 * Values are kept per key exactly as written, so arch-specific arrays stay
 * separate (`depends` and `depends_x86_64`). A pkgname section inherits
 * every pkgbase value and replaces a whole key when it sets that key (an
 * empty `depends =` line clears it), as makepkg does.
 */
struct SrcInfoPackage
{
    QString name;
    QHash<QString, QStringList> fields;

    // `key` plus `key_<arch>` (e.g. depends + depends_x86_64).
    [[nodiscard]] QStringList values(const QString& key, const QString& arch) const;
    // First value of a single-valued key, or empty.
    [[nodiscard]] QString value(const QString& key) const;
    // arch contains `arch` or "any".
    [[nodiscard]] bool supportsArch(const QString& arch) const;
};

struct SrcInfo
{
    QString pkgbase;
    QHash<QString, QStringList> baseFields;
    QVector<SrcInfoPackage> packages;

    [[nodiscard]] QString value(const QString& key) const;
    // [epoch:]pkgver-pkgrel
    [[nodiscard]] QString fullVersion() const;
    [[nodiscard]] const SrcInfoPackage* package(const QString& name) const;
    // The package named `name`, else the first one that provides it.
    [[nodiscard]] const SrcInfoPackage* packageSatisfying(const QString& dependency) const;
    // What must be installed before `makepkg` (without -s) can build this
    // base: depends of every split package plus makedepends and
    // checkdepends, each with its arch-specific variant. Deduplicated, in
    // first-seen order, as written (version constraints kept).
    [[nodiscard]] QStringList buildDependencies(const QString& arch) const;
};

struct SrcInfoParseResult
{
    bool ok = false;
    QString error;
    SrcInfo srcinfo;
};

// Parses .SRCINFO text. Fails if there is no pkgbase or pkgname, if
// pkgver/pkgrel are missing, or if a key appears before pkgbase.
[[nodiscard]] SrcInfoParseResult parseSrcInfo(const QString& text);

// The x86_64 builds ALG ships; callers pass this unless they know better.
inline const QString DefaultArch = QStringLiteral("x86_64");

/**
 * A pacman dependency string split into name, operator and version:
 * "foo>=1.2" -> {foo, >=, 1.2}; "libfoo.so=1-64" -> {libfoo.so, =, 1-64};
 * optdepends descriptions ("foo: for bar") are dropped.
 */
struct Dependency
{
    QString name;
    QString op;  // "", "=", "<", "<=", ">", ">="
    QString version;
};

[[nodiscard]] Dependency parseDependency(const QString& dependency);

// Just the name: "foo>=1.2" -> "foo". Provides-style names such as
// "libfoo.so" or "java-runtime" are kept as they are.
[[nodiscard]] QString dependencyName(const QString& dependency);

// Whether something named `name` at `version` satisfies `dependency`
// (alpm_pkg_vercmp). A constraint against an unversioned provide fails.
[[nodiscard]] bool satisfiesDependency(const QString& dependency, const QString& name, const QString& version);

#endif  // SRCINFO_H
