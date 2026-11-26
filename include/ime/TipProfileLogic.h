//
// What a TIP proves about its own conversion mode, as data instead of guesswork.
//
// The evidence-based inference (utils/CompositionScriptLogic.h) exists because
// some IMEs publish nothing: Google 日本語入力 writes only the open/close
// compartment, and WeChat IME publishes neither. The inference compensates, and it
// is correct for those, but it is the wrong tool for a TIP that DOES publish the
// conversion mode: there the published value is authoritative.
//
// This table lets a TIP be declared, so the inference can stand down for it. Two
// sources, highest first:
//   1. tip_profiles.txt (the player or the author writes it after testing a TIP)
//   2. the built-in table (only TIPs whose CLSID and behaviour are confirmed)
// Unknown TIPs keep the heuristic exactly as it is today: this file cannot make
// an unknown IME worse.
//
// No GUID is guessed here. A wrong CLSID would silently apply another IME's
// capabilities, which is worse than the heuristic it replaces.
//
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace Ime::TipProfiles
{
struct Capabilities
{
    /// Whether the composition-content inference may run for this TIP. A TIP
    /// that publishes TF_COMPARTMENT_CONVERSION itself sets this false: the
    /// published value is authoritative and the inference would overwrite it.
    /// It can only ever NARROW the inference — see ShouldInferFromComposition.
    bool inferFromComposition{true};
    /// A kana/Han composition implies NATIVE|FULLSHAPE (a Japanese IME's ひらがな).
    /// False for a TIP that publishes FULLSHAPE on its own.
    bool nativeFullShapeOnKana{true};
    /// Half-width alphanumeric input arrives through the composition-less insert
    /// path (Google 日本語入力). Diagnostics only; nothing branches on it yet.
    bool compositionLessInsert{false};
};

struct BuiltinEntry
{
    const char  *clsid;
    const char  *name;
    Capabilities caps;
};

/// Only confirmed pairs belong here. Microsoft Pinyin is the one shipped in the
/// configuration example (see contrib/config/SimpleIME.toml), so its CLSID is not
/// a guess. Its capabilities equal the defaults on purpose: a Chinese TIP never
/// reaches the inference, so declaring it changes nothing except that the
/// diagnostics can name the TIP.
inline constexpr BuiltinEntry kBuiltin[] = {
    {"{81D4E9C9-1D3B-41BC-9E6C-4B40BF79E35E}", "Microsoft Pinyin",
     Capabilities{.inferFromComposition = false, .nativeFullShapeOnKana = false, .compositionLessInsert = false}},
};

/**
 * Whether the composition-content inference may run.
 *
 * Two independent gates, both required:
 *  - the language gate (`utils/CompositionScriptLogic.h`): a Chinese TIP composes
 *    romanised pinyin, so ASCII in the preedit proves nothing there — its native
 *    mode is exactly what produces that ASCII. Applying the inference to it
 *    retracted NATIVE on every keystroke of a live composition, i.e. the language
 *    bar flipped to 「英 半角」 while the user was typing Chinese and only came
 *    back on commit (in-game 2026-11-26, 3.4.0/3.4.1: "打字时状态变为英，但实际是
 *    中文"; caused by the capability table letting a declared TIP widen the gate);
 *  - the TIP capability: a TIP that publishes its conversion mode itself must not
 *    be inferred over.
 *
 * `known` = the TIP has a row in tip_profiles.txt or the built-in table. Unknown
 * TIPs keep the language gate alone, exactly as before the table existed.
 */
[[nodiscard]] constexpr auto ShouldInferFromComposition(const bool languageAllows, const bool known, const Capabilities &caps) -> bool
{
    return languageAllows && (!known || caps.inferFromComposition);
}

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

[[nodiscard]] inline auto FindBuiltin(std::string_view clsid) -> const BuiltinEntry *
{
    if (clsid.empty())
    {
        return nullptr;
    }
    for (const auto &entry : kBuiltin)
    {
        if (EqualsIgnoreCase(entry.clsid, clsid))
        {
            return &entry;
        }
    }
    return nullptr;
}

/// One row of tip_profiles.txt. Fields, separated by '|':
///
///     clsid | infer_from_composition | fullshape_on_kana | composition_less_insert
///
/// Only the first field is required; the rest default to the capability defaults.
struct Entry
{
    std::string  clsid;
    std::string  name; ///< optional free text, fourth field
    Capabilities caps;
};

enum class LineVerdict : std::uint8_t
{
    Blank,
    Comment,
    Ok,
    Invalid,
};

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

[[nodiscard]] inline auto ParseFlag(std::string_view text, bool &out) -> bool
{
    text = Trim(text);
    if (text.empty())
    {
        return true; // not stated: keep the default
    }
    if (EqualsIgnoreCase(text, "yes") || EqualsIgnoreCase(text, "true") || text == "1")
    {
        out = true;
        return true;
    }
    if (EqualsIgnoreCase(text, "no") || EqualsIgnoreCase(text, "false") || text == "0")
    {
        out = false;
        return true;
    }
    return false;
}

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

    // Five fields: clsid | infer | fullshape | composition_less | name. The name is
    // optional and, for a four-field row, may take the fourth slot instead of the
    // flag (a non-flag word there is read as the name).
    std::string_view fields[5]{};
    std::size_t      count = 0;
    std::size_t      start = 0;
    while (count < 5)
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
    out.clsid = std::string(fields[0]);
    if (count >= 2 && !ParseFlag(fields[1], out.caps.inferFromComposition))
    {
        return LineVerdict::Invalid;
    }
    if (count >= 3 && !ParseFlag(fields[2], out.caps.nativeFullShapeOnKana))
    {
        return LineVerdict::Invalid;
    }
    if (count >= 4 && !fields[3].empty())
    {
        // The fourth field is either the composition-less flag or a display name.
        bool flag = out.caps.compositionLessInsert;
        if (ParseFlag(fields[3], flag))
        {
            out.caps.compositionLessInsert = flag;
        }
        else
        {
            out.name = std::string(fields[3]);
        }
    }
    if (count >= 5 && !fields[4].empty())
    {
        out.name = std::string(fields[4]);
    }
    return LineVerdict::Ok;
}
} // namespace Ime::TipProfiles
