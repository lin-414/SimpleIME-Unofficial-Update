#include "ime/TipProfile.h"

#include "ImeApp.h"
#include "log.h"
#include "path_utils.h"
#include "tsf/LangProfile.h"

#include <Windows.h>

#include <fstream>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace Ime::TipProfiles
{
namespace
{
std::mutex        g_mutex;
std::vector<Entry> g_entries;
bool              g_loaded = false;

auto FindEntry(std::string_view clsid) -> const Entry *
{
    for (const auto &entry : g_entries)
    {
        if (EqualsIgnoreCase(entry.clsid, clsid))
        {
            return &entry;
        }
    }
    return nullptr;
}

/// GUID text is ASCII; ToStringFromGUID2 produces wide characters.
auto NarrowGuid(const std::wstring &wide) -> std::string
{
    std::string narrow;
    narrow.reserve(wide.size());
    for (const wchar_t c : wide)
    {
        narrow.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    }
    return narrow;
}

auto ActiveClsid() -> std::string
{
    const auto &profile = Ime::ImeApp::GetInstance().GetImeWnd().GetActiveLangProfile();
    if (profile.clsid == CLSID_NULL)
    {
        return {};
    }
    return NarrowGuid(ToStringFromGUID2(profile.clsid));
}
} // namespace

auto FilePath() -> std::filesystem::path
{
    return utils::GetPluginInterfaceDir() / L"tip_profiles.txt";
}

void Load()
{
    std::lock_guard lock(g_mutex);
    if (g_loaded)
    {
        return;
    }
    g_loaded = true;

    const auto path = FilePath();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
    {
        logger::debug("No tip_profiles.txt next to the configuration; built-in TIP declarations only");
        return;
    }
    std::ifstream file(path);
    if (!file.is_open())
    {
        logger::warn("tip_profiles.txt exists but could not be opened; built-in declarations only");
        return;
    }

    std::vector<Entry> parsed;
    std::string        line;
    std::size_t        lineNumber = 0;
    while (std::getline(file, line))
    {
        ++lineNumber;
        Entry entry;
        switch (ParseLine(line, entry))
        {
            case LineVerdict::Ok:
                parsed.push_back(std::move(entry));
                break;
            case LineVerdict::Invalid:
                logger::warn("tip_profiles.txt:{}: could not be parsed; skipping that line", lineNumber);
                break;
            case LineVerdict::Blank:
            case LineVerdict::Comment:
                break;
        }
    }
    g_entries = std::move(parsed);
    logger::info("tip_profiles.txt loaded: {} declaration(s)", g_entries.size());
}

auto Resolve(const std::string_view clsid) -> Resolution
{
    if (clsid.empty())
    {
        return {};
    }
    {
        std::lock_guard lock(g_mutex);
        if (const auto *entry = FindEntry(clsid); entry != nullptr)
        {
            return {entry->caps, true};
        }
    }
    if (const auto *builtin = FindBuiltin(clsid); builtin != nullptr)
    {
        return {builtin->caps, true};
    }
    return {};
}

auto Current() -> Resolution
{
    const std::string clsid = ActiveClsid();
    return Resolve(clsid);
}

auto CurrentDescription() -> std::string
{
    const std::string clsid = ActiveClsid();
    if (clsid.empty())
    {
        return "TIP profile: none (no profile manager)";
    }
    std::string name;
    {
        std::lock_guard lock(g_mutex);
        if (const auto *entry = FindEntry(clsid); entry != nullptr)
        {
            name = entry->name;
        }
    }
    if (name.empty())
    {
        if (const auto *builtin = FindBuiltin(clsid); builtin != nullptr)
        {
            name = builtin->name;
        }
    }
    return name.empty() ? "TIP profile: " + clsid + " (not declared)" : "TIP profile: " + clsid + " (" + name + ")";
}
} // namespace Ime::TipProfiles
