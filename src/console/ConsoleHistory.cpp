#include "console/ConsoleHistory.h"

#include "ImeApp.h"
#include "log.h"

#include <RE/C/Console.h>
#include <RE/G/GFxMovie.h>
#include <RE/G/GFxMovieView.h>
#include <RE/G/GFxValue.h>
#include <RE/U/UI.h>
#include <SKSE/SKSE.h>

#include <Windows.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace Ime::Console::History
{
namespace
{
constexpr auto kCommandsPath = "_global.Console.ConsoleInstance.Commands";
constexpr auto kFileName     = "SimpleIMEConsoleHistory.txt";

std::atomic_bool s_clearRequested{false};

auto HistoryPath() -> std::optional<std::filesystem::path>
{
    // SKSE::log_directory() 指向 My Games\<game>\SKSE，去掉文件名就是 My Games\<game>。
    auto directory = SKSE::log::log_directory();
    if (!directory)
    {
        return std::nullopt;
    }
    directory->remove_filename();
    directory->append(kFileName);
    return directory;
}

auto ConsoleMovie() -> RE::GPtr<RE::GFxMovieView>
{
    auto *ui = RE::UI::GetSingleton();
    if (ui == nullptr)
    {
        return {};
    }
    const auto console = ui->GetMenu<RE::Console>();
    if (!console || !console->uiMovie)
    {
        return {};
    }
    return console->uiMovie;
}

auto Limit() -> int
{
    const int configured = ImeApp::GetInstance().GetSettings().input.consoleHistoryLimit;
    return configured > 0 ? configured : 50;
}

/// 文件里的行 → 最后 limit 条（旧的在前面，和引擎的 Commands 数组顺序一致）。
auto ReadFile() -> std::vector<std::string>
{
    std::vector<std::string> lines;
    const auto               path = HistoryPath();
    if (!path)
    {
        return lines;
    }
    std::ifstream input(*path);
    if (!input.is_open())
    {
        return lines;
    }
    std::string line;
    while (std::getline(input, line))
    {
        if (!line.empty())
        {
            lines.push_back(line);
        }
    }
    const auto limit = static_cast<std::size_t>(Limit());
    if (lines.size() > limit)
    {
        lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(limit));
    }
    return lines;
}

void WriteFile(const std::vector<std::string> &a_lines)
{
    const auto path = HistoryPath();
    if (!path)
    {
        return;
    }
    std::ofstream output(*path, std::ios::trunc);
    if (!output.is_open())
    {
        logger::warn("Console history: cannot write {}", path->string());
        return;
    }
    for (const auto &line : a_lines)
    {
        output << line << '\n';
    }
}

void LoadIntoMovie()
{
    auto movie = ConsoleMovie();
    if (!movie)
    {
        return;
    }
    auto lines = ReadFile();
    if (lines.empty())
    {
        logger::debug("Console history: nothing to restore");
        return;
    }
    RE::GFxValue commands;
    if (!movie->GetVariable(&commands, kCommandsPath) || !commands.IsArray())
    {
        logger::warn("Console history: {} is not an array (console layout changed?)", kCommandsPath);
        return;
    }
    commands.ClearElements();
    for (const auto &line : lines)
    {
        const RE::GFxValue entry(line.c_str());
        commands.PushBack(entry);
    }
    logger::info("Console history: restored {} entries", lines.size());
}

void SaveFromMovie()
{
    const auto movie = ConsoleMovie();
    if (!movie)
    {
        return;
    }
    RE::GFxValue commands;
    if (!movie->GetVariable(&commands, kCommandsPath) || !commands.IsArray())
    {
        return;
    }
    std::vector<std::string> lines;
    commands.VisitMembers([&lines]([[maybe_unused]] const char *a_name, const RE::GFxValue &a_value) {
        if (a_value.IsString())
        {
            lines.emplace_back(a_value.GetString());
        }
    });
    const auto limit = static_cast<std::size_t>(Limit());
    if (lines.size() > limit)
    {
        lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(limit));
    }
    WriteFile(lines);
    logger::info("Console history: saved {} entries", lines.size());
}
} // namespace

void OnMenuOpenClose(const bool a_opening)
{
    if (!ImeApp::GetInstance().GetSettings().input.consoleHistory)
    {
        return;
    }
    auto *tasks = SKSE::GetTaskInterface();
    if (tasks == nullptr)
    {
        return;
    }
    // 用 UI 任务而不是就地执行：菜单事件发生在引擎弹/推栈的那一刻，
    // 那时 movie 与 Commands 数组都还没稳定。
    if (a_opening)
    {
        tasks->AddUITask([] { LoadIntoMovie(); });
    }
    else
    {
        tasks->AddUITask([] { SaveFromMovie(); });
    }
}

void RequestClear()
{
    s_clearRequested.store(true, std::memory_order_release);
}

void Tick()
{
    if (!s_clearRequested.exchange(false, std::memory_order_acq_rel))
    {
        return;
    }
    if (const auto path = HistoryPath(); path.has_value())
    {
        std::ofstream truncate(*path, std::ios::trunc);
    }
    if (const auto movie = ConsoleMovie(); movie)
    {
        RE::GFxValue commands;
        if (movie->GetVariable(&commands, kCommandsPath) && commands.IsArray())
        {
            commands.ClearElements();
        }
    }
    logger::info("Console history: cleared");
}
}
