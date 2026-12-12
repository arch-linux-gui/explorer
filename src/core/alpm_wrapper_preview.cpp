// AlpmWrapper::previewInstall()/previewRemove(): prepare (never commit) a
// libalpm transaction and describe it. See transaction_preview.h.
#include "../utils/logging.h"
#include "alpm_wrapper.h"
#include "partial_upgrade.h"
#include <QCoreApplication>
#include <QHash>
#include <QSet>
#include <cstdlib>
#include <memory>

namespace
{

QString tr(const char* text)
{
    return QCoreApplication::translate("TransactionPreview", text);
}

QString fromUtf8(const char* text)
{
    return QString::fromUtf8(text ? text : "");
}

QString pkgName(alpm_pkg_t* pkg)
{
    return fromUtf8(alpm_pkg_get_name(pkg));
}

QString depString(const alpm_depend_t* dep)
{
    if (!dep)
    {
        return { };
    }
    std::unique_ptr<char, decltype(&std::free)> text(alpm_dep_compute_string(dep), &std::free);
    return fromUtf8(text.get());
}

// Frees a list whose items the caller owns.
void freeList(alpm_list_t* list, alpm_list_fn_free freeItem)
{
    alpm_list_free_inner(list, freeItem);
    alpm_list_free(list);
}

// What the question callback answers and records.
struct QuestionContext
{
    QStringList* notes = nullptr;
    // pacman --ask=4 (InstallRemovingConflicts): remove conflicting packages.
    bool removeConflicts = false;
    // Installed package removed for a conflict -> the package it conflicts with.
    QHash<QString, QString> conflicts;
};

// Answers libalpm's questions the way `pacman --noconfirm` (what
// explorer-helper runs) does, and records the ones worth telling the user.
// With removeConflicts, the conflict question is answered yes, as
// `pacman --noconfirm --ask=4` does: pacman answers every question as
// --noconfirm would, then inverts the answers whose ALPM_QUESTION_* bit is
// set in --ask (4 = ALPM_QUESTION_CONFLICT_PKG), so only that one changes.
void answerLikeNoconfirm(void* ctx, alpm_question_t* question)
{
    auto* context = static_cast<QuestionContext*>(ctx);
    QStringList* notes = context->notes;
    switch (question->type)
    {
    case ALPM_QUESTION_SELECT_PROVIDER:
    {
        auto& q = question->select_provider;
        q.use_index = 0;
        QStringList providers;
        for (alpm_list_t* i = q.providers; i; i = i->next)
        {
            auto* pkg = static_cast<alpm_pkg_t*>(i->data);
            providers.append(pkgName(pkg) + QStringLiteral(" (") + fromUtf8(alpm_db_get_name(alpm_pkg_get_db(pkg)))
                             + QLatin1Char(')'));
        }
        if (!providers.isEmpty())
        {
            notes->append(tr("Several packages provide %1: %2. pacman picks the first one, %3.")
                              .arg(depString(q.depend), providers.join(QStringLiteral(", ")), providers.first()));
        }
        break;
    }
    case ALPM_QUESTION_CONFLICT_PKG:
        // noyes(): not resolved by removing the installed package, unless
        // --ask=4 inverts that.
        question->conflict.remove = context->removeConflicts ? 1 : 0;
        if (context->removeConflicts)
        {
            // package1 is the one to install, package2 the installed one.
            const QString installed = pkgName(question->conflict.conflict->package2);
            if (!context->conflicts.contains(installed))
            {
                context->conflicts.insert(installed, pkgName(question->conflict.conflict->package1));
            }
        }
        break;
    case ALPM_QUESTION_REMOVE_PKGS:
        // noyes(): don't drop targets with unresolvable dependencies.
        question->remove_pkgs.skip = 0;
        break;
    case ALPM_QUESTION_REPLACE_PKG:
        question->replace.replace = 1;
        notes->append(tr("%1 replaces %2.").arg(pkgName(question->replace.newpkg), pkgName(question->replace.oldpkg)));
        break;
    case ALPM_QUESTION_INSTALL_IGNOREPKG:
        question->install_ignorepkg.install = 1;
        break;
    default:
        // Corrupted packages and key imports only come up when committing.
        question->any.answer = 0;
        break;
    }
}

// Owns the preview's transaction: the question callback is set for its
// lifetime and the transaction, once initialised, is always released, so
// the handle is never left in a transaction (early returns included).
class PreviewTransaction
{
public:
    PreviewTransaction(alpm_handle_t* handle, QuestionContext* context)
        : m_handle(handle)
    {
        alpm_option_set_questioncb(m_handle, answerLikeNoconfirm, context);
    }

    ~PreviewTransaction()
    {
        if (m_active && alpm_trans_release(m_handle) != 0)
        {
            spdlog::error("Failed to release preview transaction: {}", alpm_strerror(alpm_errno(m_handle)));
        }
        alpm_option_set_questioncb(m_handle, nullptr, nullptr);
    }

    PreviewTransaction(const PreviewTransaction&) = delete;
    PreviewTransaction& operator=(const PreviewTransaction&) = delete;
    PreviewTransaction(PreviewTransaction&&) = delete;
    PreviewTransaction& operator=(PreviewTransaction&&) = delete;

    [[nodiscard]] bool init(int flags)
    {
        m_active = alpm_trans_init(m_handle, flags) == 0;
        return m_active;
    }

private:
    alpm_handle_t* m_handle;
    bool m_active = false;
};

// The `data` list alpm_trans_prepare() fills in on failure; its item type
// depends on the error.
class PrepareData
{
public:
    PrepareData() = default;
    ~PrepareData()
    {
        switch (m_error)
        {
        case ALPM_ERR_UNSATISFIED_DEPS:
            freeList(m_list, [](void* item) { alpm_depmissing_free(static_cast<alpm_depmissing_t*>(item)); });
            break;
        case ALPM_ERR_CONFLICTING_DEPS:
            freeList(m_list, [](void* item) { alpm_conflict_free(static_cast<alpm_conflict_t*>(item)); });
            break;
        case ALPM_ERR_PKG_INVALID_ARCH:
            freeList(m_list, std::free);
            break;
        default:
            // No other error sets data; don't guess at item types.
            alpm_list_free(m_list);
            break;
        }
    }

    PrepareData(const PrepareData&) = delete;
    PrepareData& operator=(const PrepareData&) = delete;
    PrepareData(PrepareData&&) = delete;
    PrepareData& operator=(PrepareData&&) = delete;

    alpm_list_t** out() { return &m_list; }
    void setError(alpm_errno_t error) { m_error = error; }
    [[nodiscard]] alpm_list_t* list() const { return m_list; }

private:
    alpm_list_t* m_list = nullptr;
    alpm_errno_t m_error = ALPM_ERR_OK;
};

QStringList describePrepareFailure(alpm_errno_t error, const PrepareData& data, bool remove, bool removeConflicts)
{
    QStringList messages;
    switch (error)
    {
    case ALPM_ERR_UNSATISFIED_DEPS:
    {
        // A removal can break hundreds of packages (try glibc): one line per
        // removed dependency, with the dependents summarised.
        QStringList brokenDeps;
        QHash<QString, QStringList> dependents;
        for (alpm_list_t* i = data.list(); i; i = i->next)
        {
            const auto* miss = static_cast<alpm_depmissing_t*>(i->data);
            const QString target = fromUtf8(miss->target);
            const QString dep = depString(miss->depend);
            if (remove)
            {
                if (!dependents.contains(dep))
                {
                    brokenDeps.append(dep);
                }
                dependents[dep].append(target);
            }
            else if (miss->causingpkg)
            {
                // causingpkg: the installed package that satisfied it and is
                // removed or replaced (e.g. a conflicting driver package).
                messages.append(tr("%1 needs %2, which nothing would provide once %3 is removed or replaced.")
                                    .arg(target, dep, fromUtf8(miss->causingpkg)));
            }
            else
            {
                messages.append(tr("%1 needs %2, which no enabled repository provides.").arg(target, dep));
            }
        }
        for (const QString& dep : std::as_const(brokenDeps))
        {
            const QStringList& needers = dependents[dep];
            messages.append(needers.size() == 1
                                ? tr("%1 would be removed, but %2 depends on it.").arg(dep, needers.first())
                                : tr("%1 would be removed, but %2 installed packages depend on it: %3.")
                                      .arg(dep)
                                      .arg(needers.size())
                                      .arg(PartialUpgrade::summarizeNames(needers, 10)));
        }
        break;
    }
    case ALPM_ERR_CONFLICTING_DEPS:
        for (alpm_list_t* i = data.list(); i; i = i->next)
        {
            const auto* conflict = static_cast<alpm_conflict_t*>(i->data);
            const QString first = pkgName(conflict->package1);
            const QString second = pkgName(conflict->package2);
            const QString reason = depString(conflict->reason);
            QString message = reason == first || reason == second
                ? tr("%1 and %2 are in conflict.").arg(first, second)
                : tr("%1 and %2 are in conflict (%3).").arg(first, second, reason);
            // With removeConflicts, installed packages in conflict are
            // removed: what is left are two packages to install.
            messages.append(message + QLatin1Char(' ')
                            + (removeConflicts ? tr("They cannot be installed together.")
                                               : tr("Explorer does not remove a conflicting package for you; "
                                                    "uninstall it first.")));
        }
        break;
    case ALPM_ERR_PKG_INVALID_ARCH:
        for (alpm_list_t* i = data.list(); i; i = i->next)
        {
            messages.append(
                tr("%1 is built for a different architecture.").arg(fromUtf8(static_cast<const char*>(i->data))));
        }
        break;
    default:
        break;
    }

    if (messages.isEmpty())
    {
        messages.append(tr("libalpm could not prepare the transaction: %1").arg(fromUtf8(alpm_strerror(error))));
    }
    return messages;
}

PreviewEntry installEntry(alpm_pkg_t* pkg, alpm_db_t* localDb)
{
    PreviewEntry entry;
    entry.name = pkgName(pkg);
    entry.repository = fromUtf8(alpm_db_get_name(alpm_pkg_get_db(pkg)));
    entry.newVersion = fromUtf8(alpm_pkg_get_version(pkg));
    entry.downloadSize = alpm_pkg_download_size(pkg);
    entry.installedSizeDelta = alpm_pkg_get_isize(pkg);

    alpm_pkg_t* local = localDb ? alpm_db_get_pkg(localDb, alpm_pkg_get_name(pkg)) : nullptr;
    if (local)
    {
        entry.oldVersion = fromUtf8(alpm_pkg_get_version(local));
        entry.installedSizeDelta -= alpm_pkg_get_isize(local);
        const int cmp = alpm_pkg_vercmp(alpm_pkg_get_version(pkg), alpm_pkg_get_version(local));
        entry.action = cmp > 0 ? PreviewAction::Upgrade : cmp < 0 ? PreviewAction::Downgrade : PreviewAction::Reinstall;
    }
    return entry;
}

PreviewEntry removeEntry(alpm_pkg_t* pkg)
{
    PreviewEntry entry;
    entry.name = pkgName(pkg);
    entry.repository = QStringLiteral("local");
    entry.oldVersion = fromUtf8(alpm_pkg_get_version(pkg));
    entry.action = PreviewAction::Remove;
    entry.installedSizeDelta = -alpm_pkg_get_isize(pkg);
    return entry;
}

// What to preview: a removal (pacman -Rs/-Rdd) or an install.
struct PreviewSpec
{
    QStringList targets;
    bool remove = false;
    bool force = false;
    InstallPreviewRequest install;
};

TransactionPreview previewOnHandle(alpm_handle_t* handle, alpm_list_t* syncDbs, const PreviewSpec& spec);

}  // namespace

TransactionPreview AlpmWrapper::previewInstall(const QStringList& targets)
{
    InstallPreviewRequest request;
    request.targets = targets;
    return previewInstall(request);
}

TransactionPreview AlpmWrapper::previewInstall(const InstallPreviewRequest& request)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_initialized || !m_handle)
    {
        TransactionPreview preview;
        preview.errors.append(tr("The package databases are not open."));
        return preview;
    }
    return previewOnHandle(m_handle, m_syncDbs, PreviewSpec { request.targets, false, false, request });
}

TransactionPreview AlpmWrapper::previewRemove(const QStringList& targets, bool force)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_initialized || !m_handle)
    {
        TransactionPreview preview;
        preview.errors.append(tr("The package databases are not open."));
        return preview;
    }
    return previewOnHandle(m_handle, m_syncDbs, PreviewSpec { targets, true, force, { } });
}

TransactionPreview AlpmWrapper::previewInstallFor(const AlpmConfig& config, const InstallPreviewRequest& request)
{
    // A handle of its own: nothing is shared with the singleton, or with
    // another call on another thread.
    std::unique_ptr<alpm_handle_t, decltype(&alpm_release)> handle(openHandle(config), &alpm_release);
    if (!handle)
    {
        TransactionPreview preview;
        preview.errors.append(tr("The package databases are not open."));
        return preview;
    }
    return previewOnHandle(
        handle.get(), alpm_get_syncdbs(handle.get()), PreviewSpec { request.targets, false, false, request });
}

namespace
{

TransactionPreview previewOnHandle(alpm_handle_t* handle, alpm_list_t* syncDbs, const PreviewSpec& spec)
{
    TransactionPreview preview;
    const QStringList& targets = spec.targets;
    const bool remove = spec.remove;
    const bool force = spec.force;
    const InstallPreviewRequest& install = spec.install;

    if (targets.isEmpty())
    {
        preview.outcome = TransactionPreview::Outcome::WillFail;
        preview.errors.append(tr("No packages were given."));
        return preview;
    }

    alpm_db_t* localDb = alpm_get_localdb(handle);

    // The flags explorer-helper's pacman command line maps to: -Rs is
    // RECURSE; -Rdd is -d twice, i.e. NODEPVERSION then NODEPS; --needed is
    // NEEDED (alpm_add_pkg then skips up-to-date targets).
    int flags = ALPM_TRANS_FLAG_NOLOCK;
    if (remove)
    {
        flags |= force ? (ALPM_TRANS_FLAG_NODEPVERSION | ALPM_TRANS_FLAG_NODEPS) : ALPM_TRANS_FLAG_RECURSE;
    }
    else if (install.needed)
    {
        flags |= ALPM_TRANS_FLAG_NEEDED;
    }

    QuestionContext questions;
    questions.notes = &preview.notes;
    questions.removeConflicts = !remove && install.removeConflicts;
    PreviewTransaction transaction(handle, &questions);
    if (!transaction.init(flags))
    {
        preview.errors.append(
            tr("Could not start a preview transaction: %1").arg(fromUtf8(alpm_strerror(alpm_errno(handle)))));
        return preview;
    }

    QSet<QString> requested;
    for (const QString& target : targets)
    {
        const QByteArray name = target.toUtf8();
        alpm_pkg_t* pkg = nullptr;
        if (remove)
        {
            pkg = localDb ? alpm_db_get_pkg(localDb, name.constData()) : nullptr;
            if (!pkg)
            {
                preview.errors.append(tr("%1 is not installed.").arg(target));
                continue;
            }
        }
        else
        {
            // As `pacman -S name`: by name in repository order, then by provides.
            pkg = alpm_find_dbs_satisfier(handle, syncDbs, name.constData());
            if (!pkg)
            {
                preview.errors.append(tr("%1 was not found in the enabled repositories.").arg(target));
                continue;
            }
            alpm_pkg_t* local = localDb ? alpm_db_get_pkg(localDb, alpm_pkg_get_name(pkg)) : nullptr;
            if (install.needed && local && alpm_pkg_vercmp(alpm_pkg_get_version(pkg), alpm_pkg_get_version(local)) == 0)
            {
                // alpm_add_pkg would skip it too ("is up to date -- skipping").
                preview.skipped.append(pkgName(pkg));
                continue;
            }
        }

        const int added = remove ? alpm_remove_pkg(handle, pkg) : alpm_add_pkg(handle, pkg);
        if (added != 0 && alpm_errno(handle) != ALPM_ERR_TRANS_DUP_TARGET)
        {
            preview.errors.append(
                tr("Cannot add %1 to the transaction: %2").arg(target, fromUtf8(alpm_strerror(alpm_errno(handle)))));
            continue;
        }
        requested.insert(pkgName(pkg));
    }

    // pacman -Su adds the system's updates after the targets (a target that
    // is also an update stays a target).
    if (preview.errors.isEmpty() && !remove && install.upgradeSystem && alpm_sync_sysupgrade(handle, 0) != 0)
    {
        preview.errors.append(
            tr("Cannot add the system's updates: %1").arg(fromUtf8(alpm_strerror(alpm_errno(handle)))));
    }

    if (!preview.errors.isEmpty())
    {
        preview.outcome = TransactionPreview::Outcome::WillFail;
        return preview;
    }

    PrepareData data;
    if (alpm_trans_prepare(handle, data.out()) != 0)
    {
        const alpm_errno_t error = alpm_errno(handle);
        data.setError(error);
        preview.outcome = TransactionPreview::Outcome::WillFail;
        preview.errors = describePrepareFailure(error, data, remove, questions.removeConflicts);
        return preview;
    }

    for (alpm_list_t* i = alpm_trans_get_add(handle); i; i = i->next)
    {
        PreviewEntry entry = installEntry(static_cast<alpm_pkg_t*>(i->data), localDb);
        entry.target = requested.contains(entry.name);
        if (entry.action == PreviewAction::Reinstall)
        {
            preview.notes.append(
                tr("%1 %2 is already installed and will be reinstalled.").arg(entry.name, entry.newVersion));
        }
        else if (entry.action == PreviewAction::Downgrade)
        {
            preview.notes.append(
                tr("%1 will be downgraded from %2 to %3.").arg(entry.name, entry.oldVersion, entry.newVersion));
        }
        preview.totalDownloadSize += entry.downloadSize;
        preview.totalInstalledSizeDelta += entry.installedSizeDelta;
        preview.installs.append(std::move(entry));
    }

    for (alpm_list_t* i = alpm_trans_get_remove(handle); i; i = i->next)
    {
        PreviewEntry entry = removeEntry(static_cast<alpm_pkg_t*>(i->data));
        entry.target = remove && requested.contains(entry.name);
        entry.conflictsWith = questions.conflicts.value(entry.name);
        if (!entry.conflictsWith.isEmpty())
        {
            preview.conflictRemovals.append(entry.name);
        }
        preview.totalInstalledSizeDelta += entry.installedSizeDelta;
        preview.removals.append(std::move(entry));
    }
    preview.conflictRemovals = ConflictRemovals::normalized(preview.conflictRemovals);

    if (remove && force)
    {
        // -Rdd skips the dependency check: say what it leaves broken.
        QSet<QString> removed;
        for (const auto& entry : std::as_const(preview.removals))
        {
            removed.insert(entry.name);
        }
        for (alpm_list_t* i = alpm_trans_get_remove(handle); i; i = i->next)
        {
            auto* pkg = static_cast<alpm_pkg_t*>(i->data);
            alpm_list_t* requiredBy = alpm_pkg_compute_requiredby(pkg);
            QStringList broken;
            for (alpm_list_t* j = requiredBy; j; j = j->next)
            {
                const QString name = fromUtf8(static_cast<const char*>(j->data));
                if (!removed.contains(name))
                {
                    broken.append(name);
                }
            }
            freeList(requiredBy, std::free);
            if (!broken.isEmpty())
            {
                preview.notes.append(tr("These installed packages depend on %1 and may stop working: %2.")
                                         .arg(pkgName(pkg), PartialUpgrade::summarizeNames(broken, 10)));
            }
        }
    }

    preview.outcome = TransactionPreview::Outcome::Ready;
    return preview;
}

}  // namespace
