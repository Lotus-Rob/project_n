#include "app/focus_watch.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep

#include <doctest/doctest.h>

namespace {

TEST_CASE("a window with the focus lets go of nothing") {
    app::FocusWatch watch;
    CHECK_FALSE(watch.Take(true, false));
    CHECK_FALSE(watch.Take(true, false));
}

TEST_CASE("a loss lets go once, however long the window stays unfocused") {
    app::FocusWatch watch;
    CHECK_FALSE(watch.Take(true, false));
    CHECK(watch.Take(false, true));
    CHECK_FALSE(watch.Take(false, false));
    CHECK_FALSE(watch.Take(false, false));
}

TEST_CASE("a loss seen only as the focus's absence still lets go") {
    app::FocusWatch watch;
    CHECK(watch.Take(false, false));
}

TEST_CASE("a loss and a return within one poll lets go, and the return lets go of nothing more") {
    app::FocusWatch watch;
    CHECK(watch.Take(true, true));
    CHECK_FALSE(watch.Take(true, false));
}

TEST_CASE("a second loss after the focus returned lets go again") {
    app::FocusWatch watch;
    CHECK(watch.Take(false, true));
    CHECK_FALSE(watch.Take(true, false));
    CHECK(watch.Take(false, true));
}

} // namespace
