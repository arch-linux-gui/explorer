#include "../src/core/safe_link.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("SafeLink accepts http and https URLs", "[safe_link]")
{
    for (const char* url : { "https://example.org", "http://example.org/path?q=1", "HTTPS://Example.org/a#b" })
    {
        INFO(url);
        CHECK(SafeLink::isSafeExternalUrl(QString::fromUtf8(url)));
    }
}

TEST_CASE("SafeLink rejects non-web schemes and malformed URLs", "[safe_link]")
{
    for (const char* url : { "",
                             "   ",
                             "javascript:alert(1)",
                             "JavaScript:alert(1)",
                             "file:///etc/passwd",
                             "data:text/html,<b>x</b>",
                             "ftp://example.org",
                             "example.org",
                             "/relative/path",
                             "https://",
                             "http:///nohost",
                             "https://exa mple.org" })
    {
        INFO(url);
        CHECK_FALSE(SafeLink::isSafeExternalUrl(QString::fromUtf8(url)));
        CHECK(SafeLink::anchorHtml(QString::fromUtf8(url)).isEmpty());
    }
}

TEST_CASE("SafeLink anchorHtml escapes the href and the text", "[safe_link]")
{
    // Attributes are double-quoted, so escaping &, <, > and " is sufficient.
    const QString html = SafeLink::anchorHtml("https://example.org/?a=1&b='2'");

    CHECK(html == "<a href=\"https://example.org/?a=1&amp;b='2'\">https://example.org/?a=1&amp;b='2'</a>");
}

TEST_CASE("SafeLink rejects URLs containing raw markup characters", "[safe_link]")
{
    for (const char* url :
         { "https://example.org/\"><script>x</script>", "https://example.org/<b>", "https://exa\"mple.org" })
    {
        INFO(url);
        CHECK(SafeLink::anchorHtml(QString::fromUtf8(url)).isEmpty());
    }
}

TEST_CASE("SafeLink anchorHtml cannot be broken out of with attribute injection", "[safe_link]")
{
    const QString html = SafeLink::anchorHtml("https://example.org/\" onmouseover=\"x");
    CHECK_FALSE(html.contains("\" onmouseover=\""));
}

TEST_CASE("SafeLink anchorHtml applies an escaped style attribute", "[safe_link]")
{
    const QString html = SafeLink::anchorHtml("https://example.org", "color: #3b82f6;");
    CHECK(html == "<a href=\"https://example.org\" style=\"color: #3b82f6;\">https://example.org</a>");
}
