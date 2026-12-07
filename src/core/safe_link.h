#ifndef SAFE_LINK_H
#define SAFE_LINK_H

#include <QString>

// Turning untrusted URLs (AUR "URL" fields, sync DB metadata) into clickable
// rich-text links. Pure functions so the escaping rules are unit tested.
namespace SafeLink
{

// True only for well-formed http:// or https:// URLs with a host. Anything
// else (javascript:, file:, data:, relative or malformed URLs) is rejected.
[[nodiscard]] bool isSafeExternalUrl(const QString& url);

// An <a href> element for url with both the href and the visible text
// HTML-escaped, or an empty string when isSafeExternalUrl(url) is false. The
// caller must then show url as plain text without a link.
[[nodiscard]] QString anchorHtml(const QString& url, const QString& style = QString());

}  // namespace SafeLink

#endif  // SAFE_LINK_H
