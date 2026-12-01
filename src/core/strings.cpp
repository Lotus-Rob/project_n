#include "core/strings.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep

namespace core {

namespace {

constexpr std::string_view VALUE_PLACEHOLDER = "{value}";
constexpr std::string_view MOST_PLACEHOLDER = "{max}";
constexpr std::string_view MONTH_PLACEHOLDER = "{month}";
constexpr std::string_view DAY_PLACEHOLDER = "{day}";
constexpr std::string_view REASON_PLACEHOLDER = "{reason}";
constexpr std::string_view CONTROL_PLACEHOLDER = "{control}";
constexpr std::string_view ABILITY_PLACEHOLDER = "{ability}";
constexpr std::string_view COOLDOWN_PLACEHOLDER = "{cooldown}";

/// Writes `text` into `into`, replacing what it held: the text as it is, but where `fill` takes the text from a brace on
/// (it appends the value to `into` and gives how many bytes of the placeholder it read, or 0 for none) the value; a brace
/// that starts no placeholder stays.
template<typename FillOne>
void Scan(std::string& into, std::string_view text, const FillOne& fill) {
    into.clear();
    while (!text.empty()) {
        const std::size_t brace = text.find('{');
        into.append(text.substr(0, brace));
        if (brace == std::string_view::npos) {
            break;
        }
        text.remove_prefix(brace);
        std::size_t read = fill(into, text);
        if (read == 0) {
            into.push_back('{');
            read = 1;
        }
        text.remove_prefix(read);
    }
}

/// Writes `text` into `into` with `first` as plain decimal in place of each `firstName` and `second` in place of each
/// `secondName`; a brace that starts neither stays.
template<typename First, typename Second>
void Fill(
    std::string& into,
    std::string_view text,
    std::string_view firstName,
    First first,
    std::string_view secondName,
    Second second
) {
    Scan(into, text, [&](std::string& out, std::string_view rest) -> std::size_t {
        if (rest.starts_with(firstName)) {
            std::format_to(std::back_inserter(out), "{}", first);
            return firstName.size();
        }
        if (rest.starts_with(secondName)) {
            std::format_to(std::back_inserter(out), "{}", second);
            return secondName.size();
        }
        return 0;
    });
}

} // namespace

void FillValue(std::string& into, std::string_view text, i64 value, i64 most) {
    Fill(into, text, VALUE_PLACEHOLDER, value, MOST_PLACEHOLDER, most);
}

void FillReason(std::string& into, std::string_view text, std::string_view reason) {
    // One placeholder: Fill's second slot repeats the first, which always matches before it.
    Fill(into, text, REASON_PLACEHOLDER, reason, REASON_PLACEHOLDER, reason);
}

void FillSlotLine(
    std::string& into,
    std::string_view text,
    std::string_view control,
    std::string_view ability,
    std::string_view cooldown
) {
    Scan(into, text, [&](std::string& out, std::string_view rest) -> std::size_t {
        for (const auto& [name, value] : { std::pair{ CONTROL_PLACEHOLDER, control },
                                           std::pair{ ABILITY_PLACEHOLDER, ability },
                                           std::pair{ COOLDOWN_PLACEHOLDER, cooldown } }) {
            if (rest.starts_with(name)) {
                out.append(value);
                return name.size();
            }
        }
        return 0;
    });
    while (into.ends_with(' ')) {
        into.pop_back();
    }
}

void FillControl(std::string& into, std::string_view text, std::string_view control) {
    // One placeholder: Fill's second slot repeats the first, which always matches before it.
    Fill(into, text, CONTROL_PLACEHOLDER, control, CONTROL_PLACEHOLDER, control);
}

void FillDate(std::string& into, std::string_view text, u64 month, u32 day) {
    Fill(into, text, MONTH_PLACEHOLDER, month, DAY_PLACEHOLDER, day);
}

} // namespace core
