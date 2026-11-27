#pragma once

/// @file
/// @ingroup core
/// A fingerprint of the layout a component list saves in, so a save written with another layout is
/// refused instead of read as garbage.

#include "core/archive.hpp"
#include "core/state.hpp"
#include "core/types.hpp"

#include <concepts>
#include <type_traits>

namespace core {

namespace detail {

/// What kind of scalar a leaf is; two scalars of one size but another kind lay out differently.
enum class LeafKind : u8 {
    Integer,
    Float,
    Enum,
    Bool,
};

/// Counts the values a type's Fields() hands its archive.
class FieldCounter {
public:
    /// Counts each of `values`.
    template<typename... T>
    void operator()(const T&... /*values*/) {
        m_count += sizeof...(T);
    }

    /// How many values were handed over so far.
    [[nodiscard]] u64 Count() const {
        return m_count;
    }

private:
    u64 m_count = 0;
};

/// Mixes the layout of the values a type's Fields() hands it into a Hasher, never the values themselves.
class LayoutArchive {
public:
    /// An archive mixing into `hasher`, which must outlive it.
    explicit LayoutArchive(Hasher& hasher)
      : m_hasher{ &hasher } {
    }

    /// Mixes the layout of each of `values`, in order.
    template<typename... T>
    void operator()(const T&... values) {
        (Put(values), ...);
    }

private:
    template<typename T>
    void Put(const T& value) {
        if constexpr (Scalar<T>) {
            (*m_hasher)(static_cast<u64>(sizeof(T)), KindOf<T>());
        }
        else if constexpr (Sequence<T>) {
            (*m_hasher)(SEQUENCE_MARKER);
            Put(typename T::value_type{});
        }
        else {
            FieldCounter counter;
            value.Fields(counter);
            (*m_hasher)(STRUCT_MARKER, counter.Count());
            value.Fields(*this);
        }
    }

    template<typename T>
    static constexpr LeafKind KindOf() {
        if constexpr (std::same_as<T, bool>) {
            return LeafKind::Bool;
        }
        else if constexpr (std::is_enum_v<T>) {
            return LeafKind::Enum;
        }
        else if constexpr (std::is_floating_point_v<T>) {
            return LeafKind::Float;
        }
        else {
            return LeafKind::Integer;
        }
    }

    // Distinct from every LeafKind, so a vector never hashes like a scalar.
    static constexpr u8 SEQUENCE_MARKER = 0x80;
    static constexpr u8 STRUCT_MARKER = 0x81;

    Hasher* m_hasher;
};

} // namespace detail

/// A fingerprint of `Components`' saved layout: their count and order, each one's field count, and each
/// scalar leaf's size and kind (a vector's element type's layout after a marker). Field values never enter it.
template<typename... Components>
[[nodiscard]] u64 LayoutHash(ComponentList<Components...> /*components*/) {
    Hasher hasher;
    hasher(static_cast<u64>(sizeof...(Components)));
    detail::LayoutArchive archive{ hasher };
    const auto mix = [&archive, &hasher]<typename Component>() {
        const Component component{};
        detail::FieldCounter counter;
        component.Fields(counter);
        hasher(counter.Count());
        component.Fields(archive);
    };
    (mix.template operator()<Components>(), ...);
    return hasher.Value();
}

} // namespace core
