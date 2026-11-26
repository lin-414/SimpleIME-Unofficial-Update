//
// Pure decisions for the external host declaration table (hosts.txt).
//
// The table exists because the built-in list is source code: a mod that renames
// its DLL, or a new self-drawn UI, used to need a SimpleIME release before the
// leak healer would leave its text-entry counter alone. The same three answers a
// host can give are now also a file the player or the author can edit.
//
// Precedence, highest first:
//   1. hosts.txt row with owns stated (true grants, false denies)
//   2. InputHost contract declaration (the host says so itself)
//   3. built-in table (historical, keeps old installs working)
// A channel in hosts.txt overrides whichever source decided the ownership.
//
// File format, one row per line, fields separated by '|':
//
//     module | channel | owns_text_entry
//     quickslot.dll | engine | true
//     myui.dll | gfx |
//
// '#' starts a comment, blank lines are ignored, every field is optional except
// module. Anything unrecognized is reported with its line number and skipped: a
// typo must never silently pick a channel.
//
#pragma once

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace Hooks::HostDeclarationsLogic
{
/// One row of the file. -1 means "not stated", so a row can answer one question
/// (ownership) without pinning the other (channel).
struct Entry
{
    std::string moduleLeaf;
    int         channel{-1};       ///< 0 = engine queue, 1 = GFx, -1 = not stated
    int         ownsTextEntry{-1}; ///< 1 = owns, 0 = denies, -1 = not stated
};

enum class LineVerdict : std::uint8_t
{
    Blank,
    Comment,
    Ok,
    Invalid,
};

[[nodiscard]] constexpr auto EqualsIgnoreCase(std::string_view a, std::string_view b) -> bool
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        const auto fold = [](const char c) constexpr -> char {
            return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        };
        if (fold(a[i]) != fold(b[i]))
        {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline auto Trim(std::string_view text) -> std::string_view
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
    {
        text.remove_suffix(1);
    }
    return text;
}

inline void LowerInPlace(std::string &text)
{
    for (auto &c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
}

/// "engine" / "engine-events" / "queue" -> 0, "gfx" / "scaleform" -> 1,
/// empty string -> -1. Returns false for anything else.
[[nodiscard]] inline auto ParseChannel(std::string_view text, int &out) -> bool
{
    text = Trim(text);
    if (text.empty())
    {
        out = -1;
        return true;
    }
    if (EqualsIgnoreCase(text, "engine") || EqualsIgnoreCase(text, "engine-events") || EqualsIgnoreCase(text, "queue"))
    {
        out = 0;
        return true;
    }
    if (EqualsIgnoreCase(text, "gfx") || EqualsIgnoreCase(text, "scaleform"))
    {
        out = 1;
        return true;
    }
    return false;
}

/// Parse one line. On Ok, out is filled (moduleLeaf lower-cased).
[[nodiscard]] inline auto ParseLine(std::string_view line, Entry &out) -> LineVerdict
{
    line = Trim(line);
    if (line.empty())
    {
        return LineVerdict::Blank;
    }
    if (line.front() == '#')
    {
        return LineVerdict::Comment;
    }

    std::string_view fields[3]{};
    std::size_t      count = 0;
    std::size_t      start = 0;
    while (count < 3)
    {
        const auto bar = line.find('|', start);
        const auto end = (bar == std::string_view::npos) ? line.size() : bar;
        fields[count++] = Trim(line.substr(start, end - start));
        if (bar == std::string_view::npos)
        {
            break;
        }
        start = bar + 1;
    }

    if (fields[0].empty())
    {
        return LineVerdict::Invalid;
    }
    out.moduleLeaf = std::string(fields[0]);
    LowerInPlace(out.moduleLeaf);

    if (count >= 2 && !ParseChannel(fields[1], out.channel))
    {
        return LineVerdict::Invalid;
    }
    if (count >= 3 && !fields[2].empty())
    {
        if (EqualsIgnoreCase(fields[2], "true"))
        {
            out.ownsTextEntry = 1;
        }
        else if (EqualsIgnoreCase(fields[2], "false"))
        {
            out.ownsTextEntry = 0;
        }
        else
        {
            return LineVerdict::Invalid;
        }
    }
    return LineVerdict::Ok;
}

/// First row whose module matches, ignoring case (Windows module names do).
[[nodiscard]] inline auto Find(const std::vector<Entry> &entries, std::string_view moduleLeaf) -> const Entry *
{
    for (const auto &entry : entries)
    {
        if (EqualsIgnoreCase(entry.moduleLeaf, moduleLeaf))
        {
            return &entry;
        }
    }
    return nullptr;
}
} // namespace Hooks::HostDeclarationsLogic
