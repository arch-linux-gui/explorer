#include "srcinfo.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <alpm.h>

namespace
{

QString tr(const char* text)
{
    return QCoreApplication::translate("SrcInfo", text);
}

void appendUnique(QStringList& list, const QStringList& values)
{
    for (const auto& value : values)
    {
        if (!list.contains(value))
        {
            list.append(value);
        }
    }
}

}  // namespace

QStringList SrcInfoPackage::values(const QString& key, const QString& arch) const
{
    QStringList result = fields.value(key);
    if (!arch.isEmpty())
    {
        result += fields.value(key + '_' + arch);
    }
    return result;
}

QString SrcInfoPackage::value(const QString& key) const
{
    return fields.value(key).value(0);
}

bool SrcInfoPackage::supportsArch(const QString& arch) const
{
    const QStringList arches = fields.value(QStringLiteral("arch"));
    return arches.contains(QStringLiteral("any")) || arches.contains(arch);
}

QString SrcInfo::value(const QString& key) const
{
    return baseFields.value(key).value(0);
}

QString SrcInfo::fullVersion() const
{
    const QString epoch = value(QStringLiteral("epoch"));
    const QString version = value(QStringLiteral("pkgver")) + '-' + value(QStringLiteral("pkgrel"));
    return epoch.isEmpty() || epoch == QLatin1String("0") ? version : epoch + ':' + version;
}

const SrcInfoPackage* SrcInfo::package(const QString& name) const
{
    for (const auto& pkg : packages)
    {
        if (pkg.name == name)
        {
            return &pkg;
        }
    }
    return nullptr;
}

const SrcInfoPackage* SrcInfo::packageSatisfying(const QString& dependency) const
{
    const QString version = fullVersion();
    for (const auto& pkg : packages)
    {
        if (satisfiesDependency(dependency, pkg.name, version))
        {
            return &pkg;
        }
    }

    for (const auto& pkg : packages)
    {
        const QStringList provides = pkg.values(QStringLiteral("provides"), { });
        for (const auto& provide : provides)
        {
            const Dependency provided = parseDependency(provide);
            if (satisfiesDependency(dependency, provided.name, provided.version))
            {
                return &pkg;
            }
        }
    }
    return nullptr;
}

QStringList SrcInfo::buildDependencies(const QString& arch) const
{
    QStringList result;
    for (const auto& pkg : packages)
    {
        appendUnique(result, pkg.values(QStringLiteral("depends"), arch));
    }

    // makedepends/checkdepends are pkgbase-only in makepkg.
    SrcInfoPackage base;
    base.fields = baseFields;
    appendUnique(result, base.values(QStringLiteral("makedepends"), arch));
    appendUnique(result, base.values(QStringLiteral("checkdepends"), arch));
    return result;
}

SrcInfoParseResult parseSrcInfo(const QString& text)
{
    SrcInfoParseResult result;
    SrcInfo& info = result.srcinfo;

    SrcInfoPackage* current = nullptr;  // null while in the pkgbase section
    QStringList overridden;  // keys the current pkgname section has set
    bool haveBase = false;

    const QStringList lines = text.split('\n');
    for (int lineNo = 0; lineNo < lines.size(); ++lineNo)
    {
        const QString line = lines[lineNo].trimmed();
        if (line.isEmpty() || line.startsWith('#'))
        {
            continue;
        }

        const qsizetype eq = line.indexOf('=');
        if (eq <= 0)
        {
            result.error = tr("Malformed .SRCINFO line %1").arg(lineNo + 1);
            return result;
        }
        const QString key = line.left(eq).trimmed();
        const QString value = line.mid(eq + 1).trimmed();

        if (key == QLatin1String("pkgbase"))
        {
            if (haveBase || value.isEmpty())
            {
                result.error = tr("Unexpected pkgbase on line %1").arg(lineNo + 1);
                return result;
            }
            info.pkgbase = value;
            haveBase = true;
            continue;
        }

        if (!haveBase)
        {
            result.error = tr(".SRCINFO does not start with pkgbase");
            return result;
        }

        if (key == QLatin1String("pkgname"))
        {
            if (value.isEmpty())
            {
                result.error = tr("Empty pkgname on line %1").arg(lineNo + 1);
                return result;
            }
            SrcInfoPackage pkg;
            pkg.name = value;
            pkg.fields = info.baseFields;
            info.packages.push_back(std::move(pkg));
            current = &info.packages.last();
            overridden.clear();
            continue;
        }

        QHash<QString, QStringList>& fields = current ? current->fields : info.baseFields;
        if (current && !overridden.contains(key))
        {
            // First mention in a pkgname section replaces the inherited value.
            overridden.append(key);
            fields[key].clear();
        }
        QStringList& list = fields[key];
        if (!value.isEmpty())
        {
            list.append(value);
        }
    }

    if (!haveBase)
    {
        result.error = tr(".SRCINFO has no pkgbase");
        return result;
    }
    if (info.packages.isEmpty())
    {
        result.error = tr(".SRCINFO has no pkgname");
        return result;
    }
    if (info.value(QStringLiteral("pkgver")).isEmpty() || info.value(QStringLiteral("pkgrel")).isEmpty())
    {
        result.error = tr(".SRCINFO has no pkgver or pkgrel");
        return result;
    }

    result.ok = true;
    return result;
}

Dependency parseDependency(const QString& dependency)
{
    Dependency dep;
    QString text = dependency.trimmed();

    // optdepends: "name: description" (a ':' after a space or at the end;
    // epochs like "foo>=1:2.0" have no space).
    const qsizetype colon = text.indexOf(QLatin1String(": "));
    if (colon > 0)
    {
        text.truncate(colon);
    }
    else if (text.endsWith(':'))
    {
        text.chop(1);
    }

    const qsizetype opPos = text.indexOf(QRegularExpression(QStringLiteral("[<>=]")));
    if (opPos < 0)
    {
        dep.name = text;
        return dep;
    }

    dep.name = text.left(opPos);
    qsizetype versionPos = opPos + 1;
    if (versionPos < text.size() && text[versionPos] == '=' && text[opPos] != '=')
    {
        ++versionPos;
    }
    dep.op = text.mid(opPos, versionPos - opPos);
    dep.version = text.mid(versionPos);
    return dep;
}

QString dependencyName(const QString& dependency)
{
    return parseDependency(dependency).name;
}

bool satisfiesDependency(const QString& dependency, const QString& name, const QString& version)
{
    const Dependency dep = parseDependency(dependency);
    if (dep.name != name)
    {
        return false;
    }
    if (dep.op.isEmpty())
    {
        return true;
    }
    if (version.isEmpty())
    {
        return false;
    }

    // alpm_pkg_vercmp ignores pkgrel when either side has none, so
    // "foo>=1.2" accepts "1.2-3", as in libalpm.
    const int cmp = alpm_pkg_vercmp(version.toUtf8().constData(), dep.version.toUtf8().constData());
    if (dep.op == QLatin1String("="))
    {
        return cmp == 0;
    }
    if (dep.op == QLatin1String(">="))
    {
        return cmp >= 0;
    }
    if (dep.op == QLatin1String("<="))
    {
        return cmp <= 0;
    }
    if (dep.op == QLatin1String(">"))
    {
        return cmp > 0;
    }
    if (dep.op == QLatin1String("<"))
    {
        return cmp < 0;
    }
    return false;
}
