//
// TIP capability lookup: built-in confirmed entries plus tip_profiles.txt, resolved
// for the active text service.
//
#pragma once

#include "ime/TipProfileLogic.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace Ime::TipProfiles
{
struct Resolution
{
    Capabilities caps;
    bool         known{false}; ///< false: use the language-based heuristic as before
};

/// Path of the file this build reads (next to SimpleIME.toml).
[[nodiscard]] auto FilePath() -> std::filesystem::path;

/// Parse tip_profiles.txt if it exists. Missing is normal; malformed lines are
/// reported with their line number and skipped. Safe to call twice.
void Load();

/// Look a CLSID up: file entry first, then the built-in table. Unknown yields the
/// capability defaults with known == false.
[[nodiscard]] auto Resolve(std::string_view clsid) -> Resolution;

/// Capabilities of the active TIP. IME thread (the text store calls it while
/// composing); degrades to defaults when no profile manager exists.
[[nodiscard]] auto Current() -> Resolution;

/// One line for the diagnostics clipboard, e.g.
/// "TIP profile: {81D4...} (Microsoft Pinyin)" or "... (not declared)".
[[nodiscard]] auto CurrentDescription() -> std::string;
} // namespace Ime::TipProfiles
