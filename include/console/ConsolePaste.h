#pragma once

namespace Ime::Console::Paste
{
/// 控制台 Ctrl+V 的接管点（替代 po3_ConsolePlusPlus 的粘贴那一半）。
///
/// 触发：控制台打开期间挂着的 BSInputDeviceManager 输入 sink 看到物理 Ctrl+V
/// （DirectInput 流，与 Win32 焦点无关——IME 把焦点拿走了也照样能粘），
/// 另外 ImeWnd 那两条旧路径（WM_CHAR 0x16 / VK_V）也会转到同一个入口。
///
/// 落地：游戏线程的 UI 任务里直接改写
///   _global.Console.ConsoleInstance.CommandEntry.text / .caretIndex
/// 再 Selection.setSelection。走 GFxMovieView 的 SetVariable/Invoke，绝不往
/// TopMenu 投消息（v1.1.1 的血教训：会让控制台菜单 ProcessMessage 死循环）。
///
/// 与 po3_ConsolePlusPlus 的关系：本模块取代了它的粘贴功能，两者只能留一个。

/// 菜单开/关时由 EventHandler 调用（游戏线程）。只缓存一个原子量，
/// 好让 IME 线程入队前也能安全判断"控制台是否开着"。
void OnConsoleMenuOpenClose(bool a_opening);

/// 控制台菜单是否开着（原子量，IME 线程可读）。
[[nodiscard]] auto IsConsoleOpen() -> bool;

/// 进程里是否加载了 po3_ConsolePlusPlus.dll（只用于一条日志诊断：两个都装时提醒卸载它）。
[[nodiscard]] auto IsConsolePlusPlusLoaded() -> bool;

/// 当前是否该由我们粘贴：Unicode 粘贴开关打开、没有让位、控制台开着、不在组字。
[[nodiscard]] auto Available() -> bool;

/// 把"这次 Ctrl+V"排进 UI 任务。返回 true = 已受理（调用方吞掉按键）。
/// 跨线程安全：IME 线程（ImeWnd）和游戏线程（输入 sink）都能调。
auto QueuePaste(const char *a_trigger) -> bool;

/// 输入 sink 的入口（游戏线程）。
void NoteCtrlVPressed(const char *a_trigger);
}
