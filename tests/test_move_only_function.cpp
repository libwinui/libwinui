// SPDX-License-Identifier: MIT
// ui::Callback's own function type, tested on every platform though only some of them use it.
#include "winui/core/MoveOnlyFunction.hpp"

#include <array>
#include <memory>
#include <type_traits>
#include <utility>

#include <catch2/catch_test_macros.hpp>

using ui::detail::MoveOnlyFunction;

namespace
{

int twice(int value)
{
    return value * 2;
}

struct Box
{
    int value = 0;
    int plus(int more) const
    {
        return value + more;
    }
};

} // namespace

TEST_CASE("a move-only function holds a move-only capture", "[callback]")
{
    MoveOnlyFunction<int()> function = [owned = std::make_unique<int>(7)] { return *owned; };
    REQUIRE(function);
    CHECK(function() == 7);

    MoveOnlyFunction<int()> moved = std::move(function);
    CHECK(function == nullptr); // NOLINT(bugprone-use-after-move)
    CHECK(moved() == 7);
    STATIC_CHECK_FALSE(std::is_copy_constructible_v<MoveOnlyFunction<int()>>);
    STATIC_CHECK(std::is_nothrow_move_constructible_v<MoveOnlyFunction<int()>>);
}

TEST_CASE("a move-only function is empty without a target", "[callback]")
{
    int (*no_function)(int) = nullptr;
    CHECK_FALSE(MoveOnlyFunction<int(int)>{});
    CHECK_FALSE(MoveOnlyFunction<int(int)>{nullptr});
    CHECK_FALSE(MoveOnlyFunction<int(int)>{no_function});

    MoveOnlyFunction<int(int)> function = &twice;
    CHECK(function(4) == 8);
    function = nullptr;
    CHECK_FALSE(function);
}

TEST_CASE("a move-only function calls member functions and passes references", "[callback]")
{
    MoveOnlyFunction<int(const Box&, int)> plus = &Box::plus;
    CHECK(plus(Box{3}, 4) == 7);

    MoveOnlyFunction<void(int&)> raise = [](int& value) { ++value; };
    int                          value = 1;
    raise(value);
    CHECK(value == 2);

    MoveOnlyFunction<int(std::unique_ptr<int>)> take = [](std::unique_ptr<int> owned) { return *owned; };
    CHECK(take(std::make_unique<int>(5)) == 5);
}

TEST_CASE("a move-only function destroys its target once", "[callback]")
{
    const auto count = std::make_shared<int>(0);

    SECTION("a small one, kept in place")
    {
        MoveOnlyFunction<void()> function = [count] { ++*count; };
        MoveOnlyFunction<void()> moved    = std::move(function);
        CHECK(count.use_count() == 2);
        moved();
        moved = nullptr;
    }
    SECTION("a large one, on the heap")
    {
        MoveOnlyFunction<void()> function = [count, filler = std::array<int, 64>{}] { *count += 1 + filler[0]; };
        MoveOnlyFunction<void()> moved    = std::move(function);
        CHECK(count.use_count() == 2);
        moved();
        moved = [] {};
    }
    CHECK(*count == 1);
    CHECK(count.use_count() == 1);
}

TEST_CASE("a const move-only function is callable through const", "[callback]")
{
    const MoveOnlyFunction<int(int) const> function = [add = 3](int value) { return value + add; };
    CHECK(function(1) == 4);

    auto counter = [calls = 0]() mutable { return ++calls; };
    STATIC_CHECK_FALSE(std::is_constructible_v<MoveOnlyFunction<int() const>, decltype(counter)>);
    MoveOnlyFunction<int()> counting = counter;
    counting();
    CHECK(counting() == 2);
}

TEST_CASE("move-only functions swap", "[callback]")
{
    MoveOnlyFunction<int()> a = [] { return 1; };
    MoveOnlyFunction<int()> b = [filler = std::array<int, 64>{2}] { return filler[0]; };
    swap(a, b);
    CHECK(a() == 2);
    CHECK(b() == 1);
}
