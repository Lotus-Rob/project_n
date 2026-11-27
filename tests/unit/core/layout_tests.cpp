#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/layout.hpp"

#include <doctest/doctest.h>

namespace {

struct Base {
    u32 first = 0;
    f32 second = 0.0F;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.first, self.second);
    }
};

struct BaseAgain {
    u32 first = 0;
    f32 second = 0.0F;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.first, self.second);
    }
};

struct Extra {
    u32 first = 0;
    f32 second = 0.0F;
    bool third = false;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.first, self.second, self.third);
    }
};

struct Wide {
    u64 first = 0;
    f32 second = 0.0F;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.first, self.second);
    }
};

struct Swapped {
    f32 first = 0.0F;
    u32 second = 0;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.first, self.second);
    }
};

struct Defaulted {
    u32 first = 7;
    f32 second = 1.5F;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.first, self.second);
    }
};

struct Tag {};

struct Signed {
    i32 first = 0;
    f32 second = 0.0F;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.first, self.second);
    }
};

struct NoFields {
    template<typename Self, typename Archive>
    void Fields(this Self& /*self*/, Archive& /*archive*/) {
    }

    u8 padding = 0;
};

struct Other {
    i64 only = 0;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.only);
    }
};

struct Bytes {
    std::vector<u8> items;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.items);
    }
};

struct Words {
    std::vector<u32> items;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.items);
    }
};

struct Nested {
    Base inner;

    template<typename Self, typename Archive>
    void Fields(this Self& self, Archive& archive) {
        archive(self.inner);
    }
};

TEST_CASE("a component list's layout hash is the same for the same fields") {
    CHECK(core::LayoutHash(core::ComponentList<Base, Other>{}) == core::LayoutHash(core::ComponentList<BaseAgain, Other>{}));
}

TEST_CASE("a component list's layout hash changes when a field is added") {
    CHECK(core::LayoutHash(core::ComponentList<Base>{}) != core::LayoutHash(core::ComponentList<Extra>{}));
}

TEST_CASE("a component list's layout hash changes when a field's size changes") {
    CHECK(core::LayoutHash(core::ComponentList<Base>{}) != core::LayoutHash(core::ComponentList<Wide>{}));
}

TEST_CASE("a component list's layout hash changes when two fields of different kinds swap") {
    CHECK(core::LayoutHash(core::ComponentList<Base>{}) != core::LayoutHash(core::ComponentList<Swapped>{}));
}

TEST_CASE("a component list's layout hash changes when the components' order changes") {
    CHECK(core::LayoutHash(core::ComponentList<Base, Other>{}) != core::LayoutHash(core::ComponentList<Other, Base>{}));
}

TEST_CASE("a component list's layout hash changes when a vector's element type changes") {
    CHECK(core::LayoutHash(core::ComponentList<Bytes>{}) != core::LayoutHash(core::ComponentList<Words>{}));
}

TEST_CASE("a component list's layout hash changes when a field becomes a nested component") {
    CHECK(core::LayoutHash(core::ComponentList<Base>{}) != core::LayoutHash(core::ComponentList<Nested>{}));
}

TEST_CASE("a component list's layout hash does not change when a default value changes") {
    CHECK(core::LayoutHash(core::ComponentList<Base>{}) == core::LayoutHash(core::ComponentList<Defaulted>{}));
}

TEST_CASE("a component list's layout hash changes when a field's signedness changes") {
    CHECK(core::LayoutHash(core::ComponentList<Base>{}) != core::LayoutHash(core::ComponentList<Signed>{}));
}

TEST_CASE("a component list's layout hash counts a tag, and a tag is not a component with no fields") {
    CHECK(core::LayoutHash(core::ComponentList<Base, Tag>{}) != core::LayoutHash(core::ComponentList<Base>{}));
    CHECK(core::LayoutHash(core::ComponentList<Base, Tag>{}) != core::LayoutHash(core::ComponentList<Base, NoFields>{}));
}

// Pinned: a save compares this hash across builds, so every preset must compute the same value.
TEST_CASE("a component list's layout hash is the same on every toolchain") {
    CHECK(core::LayoutHash(core::ComponentList<Base>{}) == 0x8a59'42e4'0eeb'8844ULL);
}

} // namespace
