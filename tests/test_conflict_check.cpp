#include "../src/daemon/conflict_check.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

TransactionPreview ready(const QStringList& conflictRemovals)
{
    TransactionPreview preview;
    preview.outcome = TransactionPreview::Outcome::Ready;
    preview.conflictRemovals = conflictRemovals;
    return preview;
}

}  // namespace

TEST_CASE("ConflictCheck::validate bounds and checks both lists", "[conflict_check]")
{
    QString error;
    REQUIRE(ConflictCheck::validate({ "nvidia-580xx-utils" }, { "nvidia-utils" }, error));

    REQUIRE_FALSE(ConflictCheck::validate({ }, { "nvidia-utils" }, error));
    REQUIRE_FALSE(ConflictCheck::validate({ "nvidia-580xx-utils" }, { }, error));
    REQUIRE(error.contains("Install"));
    REQUIRE_FALSE(ConflictCheck::validate({ "--ask=255" }, { "nvidia-utils" }, error));
    REQUIRE_FALSE(ConflictCheck::validate({ "a" }, { "-Rdd" }, error));
    REQUIRE_FALSE(ConflictCheck::validate({ "a" }, { "a b" }, error));

    QStringList many;
    for (int i = 0; i <= ConflictCheck::maxNames; ++i)
    {
        many << QString("pkg%1").arg(i);
    }
    REQUIRE_FALSE(ConflictCheck::validate(many, { "a" }, error));
    REQUIRE_FALSE(ConflictCheck::validate({ "a" }, many, error));
}

TEST_CASE("ConflictCheck::evaluate lets pacman remove only the confirmed packages", "[conflict_check]")
{
    const QStringList confirmed { "nvidia-utils", "nvidia-open", "nvidia-settings" };

    SECTION("the same set, in any order")
    {
        const auto result
            = ConflictCheck::evaluate(ready({ "nvidia-open", "nvidia-settings", "nvidia-utils" }), confirmed);
        REQUIRE(result.ok);
        REQUIRE(result.lines.join('\n').contains("nvidia-open, nvidia-settings, nvidia-utils"));
    }

    SECTION("one more than confirmed")
    {
        const auto result = ConflictCheck::evaluate(
            ready({ "lib32-nvidia-utils", "nvidia-open", "nvidia-settings", "nvidia-utils" }), confirmed);
        REQUIRE_FALSE(result.ok);
        REQUIRE(result.lines.join('\n').contains("now also lib32-nvidia-utils"));
    }

    SECTION("a name the client made up is never accepted")
    {
        const auto result = ConflictCheck::evaluate(ready({ "nvidia-utils" }), { "nvidia-utils", "glibc" });
        REQUIRE_FALSE(result.ok);
        REQUIRE(result.lines.join('\n').contains("no longer glibc"));
    }

    SECTION("no conflicts at all")
    {
        REQUIRE_FALSE(ConflictCheck::evaluate(ready({ }), confirmed).ok);
    }

    SECTION("pacman would refuse, or the check could not run")
    {
        TransactionPreview fail;
        fail.outcome = TransactionPreview::Outcome::WillFail;
        fail.errors = { "lib32-nvidia-utils needs nvidia-utils=620.85.02" };
        const auto refused = ConflictCheck::evaluate(fail, confirmed);
        REQUIRE_FALSE(refused.ok);
        REQUIRE(refused.lines.contains("lib32-nvidia-utils needs nvidia-utils=620.85.02"));

        TransactionPreview unavailable;
        unavailable.errors = { "The package databases are not open." };
        REQUIRE_FALSE(ConflictCheck::evaluate(unavailable, confirmed).ok);
    }
}
