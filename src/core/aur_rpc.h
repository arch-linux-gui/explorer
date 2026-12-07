#ifndef AUR_RPC_H
#define AUR_RPC_H

#include "../utils/types.h"
#include <QByteArray>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QString>
#include <QUrl>
#include <QVector>

/**
 * @brief Pure helpers for the AUR RPC (no network, no event loop), so the
 * request building, reply parsing and version logic are unit-testable.
 */
namespace AurRpc
{

// Applied to every AUR request so a dead network can't hang a check forever.
inline constexpr int TransferTimeoutMs = 15000;

struct Reply
{
    bool ok = false;
    QString error;  // set when !ok: the RPC's own message, or why parsing failed
    QVector<PackageInfo> packages;
};

// Parses an RPC reply body. `{"type":"error","error":"..."}` (e.g. "Too many
// package results."), invalid JSON and a missing results array give !ok.
// Results without a Name are skipped.
[[nodiscard]] Reply parseReply(const QByteArray& json);

// JSON -> PackageInfo. Absent or null fields stay empty; a missing
// LastModified leaves lastUpdated invalid instead of 1970.
[[nodiscard]] PackageInfo parsePackage(const QJsonObject& obj);

// type=search URL, with the query percent-encoded ('+' as %2B, so "c++"
// isn't read as "c  ").
[[nodiscard]] QUrl searchUrl(const QString& query);

// Default URL length budget: well under the ~8 KiB request-line limits of
// common servers and proxies.
inline constexpr int MaxInfoUrlLength = 4000;

// type=info URLs for `names` (arg[]=a&arg[]=b...), split so each URL stays
// within `maxLength` characters (fully encoded). A single name that is longer
// than the budget still gets its own URL. Empty and duplicate names are
// dropped; order is kept. No names -> no URLs.
[[nodiscard]] QList<QUrl> infoUrls(const QStringList& names, int maxLength = MaxInfoUrlLength);

// A GET request for the AUR with the transfer timeout and a User-Agent set.
[[nodiscard]] QNetworkRequest makeRequest(const QUrl& url);

// True only if `candidate` is newer than `installed` by pacman's rules
// (alpm_pkg_vercmp: epochs, pkgrel, alphanumeric segments). Equal versions
// and downgrades are not updates.
[[nodiscard]] bool isNewerVersion(const QString& candidate, const QString& installed);

// Updates for `installed` (name + version of each foreign package) given the
// AUR's current packages. Packages missing from `aur` are skipped.
QVector<UpdateInfo> findUpdates(const QVector<PackageInfo>& installed, const QVector<PackageInfo>& aur);

}  // namespace AurRpc

#endif  // AUR_RPC_H
