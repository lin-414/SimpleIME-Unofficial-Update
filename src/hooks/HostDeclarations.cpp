#include "hooks/HostDeclarations.h"

#include "log.h"
#include "path_utils.h"

#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace Hooks::HostDeclarations
{
namespace
{
std::mutex                                g_mutex;
std::vector<HostDeclarationsLogic::Entry> g_entries;
bool                                      g_loaded = false;
} // namespace

auto FilePath() -> std::filesystem::path
{
    return utils::GetPluginInterfaceDir() / L"hosts.txt";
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
        logger::debug("No hosts.txt next to the configuration; built-in and contract declarations only");
        return;
    }

    std::ifstream file(path);
    if (!file.is_open())
    {
        logger::warn("hosts.txt exists but could not be opened; built-in and contract declarations only");
        return;
    }

    std::vector<HostDeclarationsLogic::Entry> parsed;
    std::string                               line;
    std::size_t                               lineNumber = 0;
    while (std::getline(file, line))
    {
        ++lineNumber;
        HostDeclarationsLogic::Entry entry;
        switch (HostDeclarationsLogic::ParseLine(line, entry))
        {
            case HostDeclarationsLogic::LineVerdict::Ok:
                parsed.push_back(std::move(entry));
                break;
            case HostDeclarationsLogic::LineVerdict::Invalid:
                logger::warn("hosts.txt:{}: could not be parsed; skipping that line", lineNumber);
                break;
            case HostDeclarationsLogic::LineVerdict::Blank:
            case HostDeclarationsLogic::LineVerdict::Comment:
                break;
        }
    }

    g_entries = std::move(parsed);
    logger::info("hosts.txt loaded: {} declaration(s)", g_entries.size());
}

auto Lookup(const std::string &moduleLeaf, HostDeclarationsLogic::Entry &out) -> bool
{
    std::lock_guard lock(g_mutex);
    const auto     *entry = HostDeclarationsLogic::Find(g_entries, moduleLeaf);
    if (entry == nullptr)
    {
        return false;
    }
    out = *entry;
    return true;
}

auto EntryCount() -> std::size_t
{
    std::lock_guard lock(g_mutex);
    return g_entries.size();
}
} // namespace Hooks::HostDeclarations
