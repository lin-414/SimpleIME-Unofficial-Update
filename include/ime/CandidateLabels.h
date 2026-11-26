//
// The one place that splits a candidate label into its parts.
//
// The data layer bakes labels as "{n}. {word}" (see the IME backends), and both
// renderers need the two halves: the ImGui row paints the digit dim with a small
// gap (Win11 look), the DOM panel does the same with two spans. The split used to
// exist twice, once in C++ and once as a regular expression in the injected
// script; keeping it here means a change in the label format cannot drift.
//
#pragma once

#include <string_view>

namespace Ime::CandidateLabels
{
struct Split
{
    std::string_view number; ///< empty when the label carries no "{n}. " prefix
    std::string_view word;
};

[[nodiscard]] inline auto SplitNumber(std::string_view label) -> Split
{
    const auto separator = label.find(". ");
    if (separator == std::string_view::npos)
    {
        return {{}, label};
    }
    return {label.substr(0, separator), label.substr(separator + 2)};
}
} // namespace Ime::CandidateLabels
