#include "../src/core/combined_request.h"
#include "../src/core/result_view.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

QStringList names(const QVector<PackageInfo>& packages)
{
    QStringList out;
    for (const auto& pkg : packages)
    {
        out.append(pkg.name);
    }
    return out;
}

PackageInfo pkg(const QString& name, const QString& repository, const QString& description = { })
{
    return PackageInfo(name, "1.0-1", description, repository);
}

}  // namespace

TEST_CASE("CombinedRequest merges local and AUR parts", "[combined_request]")
{
    CombinedRequest<PackageInfo> request;
    const quint64 gen = request.start();

    REQUIRE_FALSE(request.isComplete());
    REQUIRE(request.setRemote(gen, { pkg("yay", "AUR") }));
    REQUIRE_FALSE(request.isComplete());
    REQUIRE(request.setLocal(gen, { pkg("firefox", "extra") }));
    REQUIRE(request.isComplete());
    REQUIRE_FALSE(request.remoteFailed());
    // Local first, whatever order the answers came in.
    REQUIRE(names(request.results()) == QStringList { "firefox", "yay" });
}

TEST_CASE("CombinedRequest keeps local results when the AUR part fails", "[combined_request]")
{
    CombinedRequest<PackageInfo> request;
    const quint64 gen = request.start();
    REQUIRE(request.setLocal(gen, { pkg("firefox", "extra"), pkg("firefox-i18n-de", "extra") }));
    REQUIRE(request.setRemoteFailed(gen, "Host not found"));

    REQUIRE(request.isComplete());
    REQUIRE(request.remoteFailed());
    REQUIRE(request.remoteError() == "Host not found");
    REQUIRE(names(request.results()) == QStringList { "firefox", "firefox-i18n-de" });

    SECTION("an empty error message still counts as a failure")
    {
        const quint64 next = request.start();
        REQUIRE(request.setRemoteFailed(next, { }));
        REQUIRE(request.remoteFailed());
    }
}

TEST_CASE("CombinedRequest drops answers for an older generation", "[combined_request]")
{
    CombinedRequest<UpdateInfo> request;
    const quint64 first = request.start();
    REQUIRE(request.setLocal(first, { UpdateInfo("old", "1", "2", "core") }));

    const quint64 second = request.start();
    REQUIRE(second != first);
    REQUIRE_FALSE(request.localDone());
    REQUIRE(request.results().isEmpty());

    // The first request's answers arrive late: ignored.
    REQUIRE_FALSE(request.setLocal(first, { UpdateInfo("stale", "1", "2", "core") }));
    REQUIRE_FALSE(request.setRemote(first, { UpdateInfo("stale-aur", "1", "2", "AUR") }));
    REQUIRE_FALSE(request.setRemoteFailed(first, "late failure"));
    REQUIRE_FALSE(request.localDone());
    REQUIRE_FALSE(request.remoteDone());

    REQUIRE(request.setLocal(second, { UpdateInfo("new", "1", "2", "core") }));
    REQUIRE(request.results().size() == 1);
    REQUIRE(request.results()[0].name == "new");
}

TEST_CASE("CombinedRequest takes each part once and never generation 0", "[combined_request]")
{
    CombinedRequest<PackageInfo> request;
    REQUIRE_FALSE(request.isCurrent(0));
    REQUIRE_FALSE(request.setLocal(0, { pkg("x", "core") }));

    const quint64 gen = request.start();
    REQUIRE(request.setLocal(gen, { pkg("a", "core") }));
    REQUIRE_FALSE(request.setLocal(gen, { pkg("b", "core") }));
    REQUIRE(request.setRemoteFailed(gen, "timeout"));
    REQUIRE_FALSE(request.setRemote(gen, { pkg("c", "AUR") }));
    REQUIRE(names(request.results()) == QStringList { "a" });
}

TEST_CASE("ResultView::gridCell is row-major", "[result_view]")
{
    REQUIRE(ResultView::gridCell(0, 3).row == 0);
    REQUIRE(ResultView::gridCell(0, 3).column == 0);
    REQUIRE(ResultView::gridCell(2, 3).column == 2);
    REQUIRE(ResultView::gridCell(3, 3).row == 1);
    REQUIRE(ResultView::gridCell(3, 3).column == 0);
    REQUIRE(ResultView::gridCell(10, 3).row == 3);
    REQUIRE(ResultView::gridCell(10, 3).column == 1);
    // Degenerate widths behave like a single column.
    REQUIRE(ResultView::gridCell(4, 0).row == 4);
    REQUIRE(ResultView::gridCell(4, 0).column == 0);
}

TEST_CASE("ResultView::chunkEnd splits a list into bounded chunks", "[result_view]")
{
    REQUIRE(ResultView::chunkEnd(0, 0, 50) == 0);
    REQUIRE(ResultView::chunkEnd(0, 10, 50) == 10);
    REQUIRE(ResultView::chunkEnd(0, 120, 50) == 50);
    REQUIRE(ResultView::chunkEnd(50, 120, 50) == 100);
    REQUIRE(ResultView::chunkEnd(100, 120, 50) == 120);
    REQUIRE(ResultView::chunkEnd(120, 120, 50) == 120);
    REQUIRE(ResultView::chunkEnd(0, 5, 0) == 1);  // always makes progress

    int begin = 0;
    int chunks = 0;
    while (begin < 1234)
    {
        const int end = ResultView::chunkEnd(begin, 1234, 100);
        REQUIRE(end > begin);
        REQUIRE(end - begin <= 100);
        begin = end;
        ++chunks;
    }
    REQUIRE(begin == 1234);
    REQUIRE(chunks == 13);
}

TEST_CASE("ResultView filters by repository and text", "[result_view]")
{
    const QVector<PackageInfo> packages = { pkg("firefox", "extra", "Web browser"),
                                            pkg("linux", "core", "The Linux kernel"),
                                            pkg("yay", "AUR", "Yet another yogurt"),
                                            pkg("brave-bin", "aur", "Web browser from Brave") };

    REQUIRE(ResultView::filterByRepository(packages, "all").size() == 4);
    REQUIRE(ResultView::filterByRepository(packages, { }).size() == 4);
    REQUIRE(names(ResultView::filterByRepository(packages, "core")) == QStringList { "linux" });
    // The AUR is "AUR" in search results and "aur" in the featured list.
    REQUIRE(names(ResultView::filterByRepository(packages, "AUR")) == QStringList { "yay", "brave-bin" });
    REQUIRE(ResultView::filterByRepository(packages, "multilib").isEmpty());

    REQUIRE(ResultView::filterByText(packages, "  ").size() == 4);
    REQUIRE(names(ResultView::filterByText(packages, "BROWSER")) == QStringList { "firefox", "brave-bin" });
    REQUIRE(names(ResultView::filterByText(packages, "lin")) == QStringList { "linux" });
}
