#pragma once

namespace Ime::Console::History
{
/// 控制台命令历史（替代 po3_ConsolePlusPlus 的历史缓存那一半）。
///
/// 控制台打开时把文件里的历史灌进
///   _global.Console.ConsoleInstance.Commands
/// 关闭时把它读出来写回文件。文件放在 SKSE 日志目录旁边（与 Console++ 同目录，
/// 但用自己的文件名，互不覆盖）：My Games\Skyrim Special Edition\SKSE\SimpleIMEConsoleHistory.txt
///
/// 开关：settings.input.consoleHistory / consoleHistoryLimit。

/// 菜单开/关事件（游戏线程，由 EventHandler 转发）。
void OnMenuOpenClose(bool a_opening);

/// 设置界面的"清空控制台历史"：清文件 + 清当前控制台里的数组。
/// 可在渲染线程调用，真正的工作留给 Tick。
void RequestClear();

/// 游戏线程每帧调用（ImeMenu::PostDisplay）。
void Tick();
}
