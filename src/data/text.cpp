#include "data/internal/text.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/types.hpp"

namespace data::internal {

namespace {

constexpr u32 LAST_CODE_POINT = 0x10FFFF;
constexpr u32 FIRST_SURROGATE = 0xD800;
constexpr u32 LAST_SURROGATE = 0xDFFF;
constexpr u32 LAST_C0 = 0x1F;
constexpr u32 DELETE_CHARACTER = 0x7F;
constexpr u32 LAST_C1 = 0x9F;

constexpr u8 CONTINUATION_MASK = 0xC0;
constexpr u8 CONTINUATION_MARK = 0x80;
constexpr u8 CONTINUATION_PAYLOAD = 0x3F;
constexpr u32 CONTINUATION_BITS = 6;

bool IsControl(u32 codePoint) {
    return codePoint <= LAST_C0 || (codePoint >= DELETE_CHARACTER && codePoint <= LAST_C1);
}

/// What a sequence's first byte says: how many bytes it has, the least code point that needs that many (a shorter code
/// point in more bytes is overlong) and the code point's bits that the first byte holds. A length of 0: it starts none.
struct Lead {
    std::size_t length = 0;
    u32 least = 0;
    u32 bits = 0;
};

struct LeadForm {
    u8 first = 0;
    u8 last = 0;
    Lead lead;
};

// C0, C1 and F5 to FF start nothing valid: C0 and C1 could only begin an overlong two-byte form.
constexpr std::array<LeadForm, 4> LEADS{ {
    { .first = 0x00, .last = 0x7F, .lead = { .length = 1, .least = 0, .bits = 0x7F } },
    { .first = 0xC2, .last = 0xDF, .lead = { .length = 2, .least = 0x80, .bits = 0x1F } },
    { .first = 0xE0, .last = 0xEF, .lead = { .length = 3, .least = 0x800, .bits = 0x0F } },
    { .first = 0xF0, .last = 0xF4, .lead = { .length = 4, .least = 0x10000, .bits = 0x07 } },
} };

Lead LeadOf(u8 byte) {
    for (const LeadForm& form : LEADS) {
        if (byte >= form.first && byte <= form.last) {
            return { .length = form.lead.length, .least = form.lead.least, .bits = byte & form.lead.bits };
        }
    }
    return {};
}

} // namespace

std::optional<std::string> TextFault(std::string_view text) {
    std::size_t start = 0;
    while (start < text.size()) {
        const Lead lead = LeadOf(static_cast<u8>(text[start]));
        if (lead.length == 0 || start + lead.length > text.size()) {
            return std::format("isn't UTF-8 at byte {}", start + 1);
        }
        u32 codePoint = lead.bits;
        for (std::size_t offset = 1; offset < lead.length; ++offset) {
            const auto next = static_cast<u8>(text[start + offset]);
            if ((next & CONTINUATION_MASK) != CONTINUATION_MARK) {
                return std::format("isn't UTF-8 at byte {}", start + offset + 1);
            }
            codePoint = (codePoint << CONTINUATION_BITS) | (next & CONTINUATION_PAYLOAD);
        }
        const bool surrogate = codePoint >= FIRST_SURROGATE && codePoint <= LAST_SURROGATE;
        if (codePoint < lead.least || codePoint > LAST_CODE_POINT || surrogate) {
            return std::format("isn't UTF-8 at byte {}", start + 1);
        }
        if (IsControl(codePoint)) {
            return std::format("holds U+{:04X}, a control character", codePoint);
        }
        start += lead.length;
    }
    return std::nullopt;
}

} // namespace data::internal
