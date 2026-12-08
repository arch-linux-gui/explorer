#include "safe_link.h"

#include <QUrl>

namespace SafeLink
{

bool isSafeExternalUrl(const QString& url)
{
    const QString trimmed = url.trimmed();
    if (trimmed.isEmpty())
    {
        return false;
    }

    const QUrl parsed(trimmed, QUrl::StrictMode);
    if (!parsed.isValid() || parsed.host().isEmpty())
    {
        return false;
    }

    const QString scheme = parsed.scheme().toLower();
    return scheme == QLatin1String("http") || scheme == QLatin1String("https");
}

QString anchorHtml(const QString& url, const QString& style)
{
    if (!isSafeExternalUrl(url))
    {
        return QString();
    }

    const QUrl parsed(url.trimmed(), QUrl::StrictMode);
    const QString href = QString::fromUtf8(parsed.toEncoded()).toHtmlEscaped();
    const QString text = url.trimmed().toHtmlEscaped();

    if (style.isEmpty())
    {
        return QStringLiteral("<a href=\"%1\">%2</a>").arg(href, text);
    }
    return QStringLiteral("<a href=\"%1\" style=\"%2\">%3</a>").arg(href, style.toHtmlEscaped(), text);
}

}  // namespace SafeLink
