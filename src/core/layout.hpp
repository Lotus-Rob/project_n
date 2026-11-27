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
    SignedInteger,
    UnsignedInteger,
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
    void operator()(const T&... values) const {
        (Put(values), ...);
    }

private:
    template<typename T>
    void Put(const T& value) const {
        if constexpr (Scalar<T>) {
            (*m_hasher)(static_cast<u64>(sizeof(T)), KindOf<T>());
        }
        else if constexpr (Sequence<T>) {
            (*m_hasher)(SEQUENCE_MARKER);
            Put(typename T::value_type{});
        }
        else if constexpr (std::is_empty_v<T>) {
            // A tag stores no value, so it must not look like a component with no fields.
            (*m_hasher)(TAG_MARKER);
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
        else if constexpr (std::is_signed_v<T>) {
            return LeafKind::SignedInteger;
        }
        else {
            return LeafKind::UnsignedInteger;
        }
    }

    // Distinct from every LeafKind and from each other, so a vector, a struct or a tag never hashes like a scalar.
    static constexpr u8 SEQUENCE_MARKER = 0x80;
    static constexpr u8 STRUCT_MARKER = 0x81;
    static constexpr u8 TAG_MARKER = 0x82;

    Hasher* m_hasher;
};

} // namespace detail

/// A fingerprint of `Components`' saved layout: their count and order, each one's field count, and each
/// scalar leaf's size and kind (a vector's element type's layout after a marker). Field values never enter it.
template<typename... Components>
[[nodiscard]] u64 LayoutHash(ComponentList<Components...> /*components*/) {
    Hasher hasher;
    hasher(static_cast<u64>(sizeof...(Components)));
    const detail::LayoutArchive archive{ hasher };
    (archive(Components{}), ...);
    return hasher.Value();
}

} // namespace core
