#include <hooks/FgForeignPresentPolicy.h>

#include <cstdio>

static int failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                                           \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (false)

struct FakeObject
{
    int identity = 0;
    int secondInterface = 0;
};

static void PassThroughRules()
{
    using FgForeignPresentPolicy::PassThrough;
    static_assert(!PassThrough(false, true, true));
    static_assert(PassThrough(false, true, false));
    static_assert(!PassThrough(false, false, false));
    static_assert(!PassThrough(false, false, true));
    static_assert(PassThrough(true, false, true));
    static_assert(PassThrough(true, true, true));
}

static void ComIdentity()
{
    using FgForeignPresentPolicy::AliasCache;
    using FgForeignPresentPolicy::SameObject;

    FakeObject registered;
    FakeObject old;
    int queries = 0;
    bool failQueries = false;
    auto query = [&](const void* pointer) -> const void*
    {
        ++queries;
        if (failQueries)
            return nullptr;
        if (pointer == &registered.identity || pointer == &registered.secondInterface)
            return &registered.identity;
        if (pointer == &old.identity || pointer == &old.secondInterface)
            return &old.identity;
        return nullptr;
    };

    AliasCache cache;
    bool newAlias = true;
    CHECK(SameObject(&registered.identity, &registered.identity, cache, query, &newAlias));
    CHECK(!newAlias && queries == 0);

    CHECK(SameObject(&registered.secondInterface, &registered.identity, cache, query, &newAlias));
    CHECK(newAlias && queries == 2);

    CHECK(SameObject(&registered.secondInterface, &registered.identity, cache, query, &newAlias));
    CHECK(!newAlias && queries == 2);

    CHECK(!SameObject(&old.identity, &registered.identity, cache, query, &newAlias));
    CHECK(!SameObject(&old.secondInterface, &registered.identity, cache, query, &newAlias));
    CHECK(!newAlias);

    FakeObject next;
    queries = 0;
    CHECK(!SameObject(&registered.secondInterface, &next.identity, cache, query));
    CHECK(queries == 2);

    CHECK(!SameObject(&old.identity, nullptr, cache, query));
    AliasCache fresh;
    failQueries = true;
    CHECK(!SameObject(&registered.secondInterface, &registered.identity, fresh, query));
}

int main()
{
    PassThroughRules();
    ComIdentity();
    if (failures != 0)
        std::printf("FAILED: %d policy check(s)\n", failures);
    else
        std::printf("PASS: XeFG pass-through, COM identity, aliases, cache and new registrations\n");
    return failures == 0 ? 0 : 1;
}
