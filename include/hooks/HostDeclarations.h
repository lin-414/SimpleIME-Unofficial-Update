//
// External host declaration table: Data/SKSE/Plugins/hosts.txt (next to
// SimpleIME.toml). Loaded once at plugin load; edits take effect next launch.
//
#pragma once

#include "hooks/HostDeclarationsLogic.h"

#include <cstddef>
#include <filesystem>
#include <string>

namespace Hooks::HostDeclarations
{
/// Path of the file this build reads (next to SimpleIME.toml).
[[nodiscard]] auto FilePath() -> std::filesystem::path;

/// Parse the file if it exists. A missing file is normal; a malformed line is
/// reported with its line number and skipped, because a broken declaration must
/// never stop the plugin. Safe to call more than once (the second call is a no-op).
void Load();

/// Row for a module leaf (case-insensitive), or false when the file has none.
[[nodiscard]] auto Lookup(const std::string &moduleLeaf, HostDeclarationsLogic::Entry &out) -> bool;

/// How many rows were accepted (diagnostics).
[[nodiscard]] auto EntryCount() -> std::size_t;
} // namespace Hooks::HostDeclarations
