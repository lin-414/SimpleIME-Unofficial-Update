//
// Created by jamie on 2025/3/1.
//

#pragma once

#include "RE/GFxCharEvent.h"
#include "core/State.h"
#include "log.h"

#include <cstdint>

namespace Ime
{
inline auto align_to(int value, int alignment) -> int
{
    return ((value + alignment - 1) / alignment) * alignment;
}

/// Committed-text strip list shared by the Scaleform and WM_CHAR/ImGui commit
/// routes: grave would toggle the console when echoed back, and the middle dot
/// is the CJK list separator the engine treats as a hotkey. (UIPlatform's DOM
/// route deliberately does NOT strip — see UIPlatformBridge::QueueText.)
inline bool ShouldStripCommittedChar(const wchar_t c)
{
    return c == L'`' || c == L'·';
}

namespace Skyrim
{
inline void ShowMenu(const RE::BSFixedString &a_menuName)
{
    if (auto *const messageQueue = RE::UIMessageQueue::GetSingleton(); messageQueue != nullptr)
    {
        messageQueue->AddMessage(a_menuName, RE::UI_MESSAGE_TYPE::kShow, nullptr);
    }
}

inline void HideMenu(const RE::BSFixedString &a_menuName)
{
    if (auto *const messageQueue = RE::UIMessageQueue::GetSingleton(); messageQueue != nullptr)
    {
        messageQueue->AddMessage(a_menuName, RE::UI_MESSAGE_TYPE::kHide, nullptr);
    }
}

/// 把上屏文字投递给当前的文本目标。
/// @param a_stripReservedChars 过滤回显用的保留字符（反引号会开控制台、中点会被引擎当热键）。
///        上屏/组字/直通按键都要开；**粘贴的剪贴板文本要关**——那是用户内容，不是回显。
void SendUiString(std::wstring_view wstringView, bool a_stripReservedChars = true);

/// 用剪贴板的 @c CF_UNICODETEXT 文本完成一次 Ctrl+V：先放掉 Scaleform 侧的 Ctrl 状态
/// （控制台在 Ctrl 按住时忽略字符输入），再把文本当"上屏文字"按 SendUiString 的既有通道
/// 投递（Scaleform 字段走 GFx 字符事件，ImGui/桥接宿主走各自的队列）。
///
/// 两个调用点共用一个实现：ImeMenu::OnCharEvent（IME 关闭、'v' 还能到 Scaleform 时）和
/// ImeWnd 的 WM_CHAR 0x16（IME 开着、Win32 焦点在这个窗口、Ctrl+V 只剩控制字符时）。
/// 跨线程安全：只往 UIMessageQueue 里投消息。
///
/// @return false = 配置里关了 Unicode 粘贴，或剪贴板没有 Unicode 文本；调用方必须放行
///         这个按键（注释里的"always pass paste event even we can't handle it"）。
[[nodiscard]] auto PasteClipboardUnicode() -> bool;

/// 当前文本目标是否为"直读引擎输入队列"的外部 ImGui 宿主（EngineEvents 通道）。只用于
/// 选择投递通道（引擎队列 vs GFx 字符事件）——不再用于跳过直通转发：引擎为同一物理键
/// 自己生成的 CharEvent 现已由分发钩子中和，直通转发是所有宿主唯一的字母来源。
[[nodiscard]] auto ExternalImGuiHostReadsEngineQueue() -> bool;

/// 游戏线程每帧调用：判定当前文本目标是否为"无 Scaleform 字段"的界面。
void PollExternalImGuiSurface();

/// 当前文本目标是否由模组自己的 ImGui 界面持有（`PollExternalImGuiSurface` 的结论）。
/// 设置窗暂停（ToolWindowMenu::SyncSettingsWindowPause）在它成立期间让位：这类界面
/// 把游戏暂停当作"自己已失效"，一暂停就会被宿主关掉。
[[nodiscard]] auto IsExternalImGuiSurface() -> bool;

/// 由 `ControlMap::AllowTextInput` 的 detour 调用：告知是谁把文本输入计数认领/释放了。
/// 认领者模块是泄漏治愈器唯一能用来区分"模组自己的 ImGui 界面持着租约"和"没人认领的
/// 残留计数"的依据——这两类宿主在引擎状态上完全同形（计数 > 0、菜单栈上只剩 always-open
/// 菜单），差别只在认领者是谁。见 IsTextEntryCountOwnedByImGuiHost。
/// @param callerAddress detour 里的 `_ReturnAddress()`，即 AllowTextInput 的调用点
void NoteTextEntryCountChange(const void *callerAddress, bool allow, std::uint8_t count);

/// 当前文本输入计数是否由"菜单栈上没有代表"的声明模组 ImGui 宿主持有（声明表见 Utils.cpp）。
/// 成立时泄漏治愈器不得清零：这类宿主的认领只发生在字段焦点跳变的那一刻，计数被我们清零
/// 后它不会重新认领，字段不重新点开就再也输不进去（SKSEMF 2026-10-04 实测的同一形状）。
[[nodiscard]] auto IsTextEntryCountOwnedByImGuiHost() -> bool;

/// 是否加载了"屏蔽 Caps Lock 大小写切换"的模组（Kill Caps Lock NG / KillCapsLockNG.dll，
/// Nexus 99090；判定见 CharDeliveryLogic::IsCapsBlockingModuleName）。这类模组打掉的是
/// **游戏自己的**大小写翻转指令（实测 AE 1.6.1170 在 `SkyrimSE.exe+0xCDE200` 的 `sete al`），
/// 而输入法掌键盘期间引擎的字符事件被 ImeMenu 吞掉、字母由我们转发（Windows 生成的，
/// 带 Caps 效果），补丁便不再生效——玩家在控制台里一开 Caps Lock 又变大写了。判定成立时
/// 转发路径按同样语义去掉 Caps 效果（保留 Shift），见 ImeWnd::HandleCharMessage。
/// 结果缓存：SKSE 插件在启动期全部加载完毕，首次文本输入远在其后。
[[nodiscard]] auto IsCapsLockToggleBlocked() -> bool;

/// 投递前对 ASCII 字母做大小写归一化：**仅在检测到上面这类模组时**生效
/// （没有它时游戏本身认 Caps，用户可能就想打 "SWORD"）。Shift 取左右两键分别判定，
/// 泛化 VK_SHIFT 在 GetAsyncKeyState 下语义有歧义。两条"按键直通"投递路径共用它：
/// ImeWnd 的 WM_CHAR 转发与 TextStore 的无组字直写投递（Google 日本語入力半角英数），
/// 保证同一份语义——报告者可能只走其中一条。
[[nodiscard]] auto NormalizeCapsCaseIfBlockerLoaded(wchar_t c) -> wchar_t;

/// 游戏线程每帧调用：与宿主界面握手（窗口属性，同进程）。
/// - `SimpleIME.Composing`：组字期间存在，值是最后一次刷新的 GetTickCount64()。
///   界面方应在它"新鲜"（<500ms）期间丢弃 ASCII 字符事件——那些字母是输入法的
///   预编辑串，上屏文字由我们另行投递。我们异常退出时属性停止刷新，界面自动恢复。
/// - `SimpleIME.ImeAware`：界面方初始化时挂上，声明它实现了上面的约定；我们随即
///   不再做退格补偿（否则会把玩家真正写下的文字删掉）。
void PublishCompositionState();

/// 组字一开始（以及每次组字内容变化）由文本服务同步调用，IME 线程。
/// 只靠 PostDisplay 的每帧刷新会晚一帧：第一个字母已经作为 CharEvent 被宿主界面
/// 收进字面了。SetPropW 可以跨线程调用，所以直接在组字起点打这个标记。
void MarkCompositionActive();

/// 游戏线程每帧调用：把排队的上屏文字投成引擎输入事件（先退格、再字符，按帧分批）。
void DrainPendingCommittedText();

/// 记录"这一次物理 Enter 的按下沿被输入法用于提交组字"。控制台的命令执行在
/// `KeyboardEvent.KEY_UP`（Console.as 的 onKeyUp），而提交回调已经把 IN_COMPOSING 清掉，
/// 等输入事件到达时状态门已经认不出这个回车；于是控制台会拿上一行文本执行。
/// ImeWnd 在消费回车提交时调用本函数，ImeMenu 在抬起沿到达时把它吞掉。
void NoteCompositionCommitKey();

/// 新的一次 Enter 按下沿不是提交组字时调用：让上一次提交留下的记录失效。
void ClearCompositionCommitKey();

/// ImeMenu 的按键事件入口在 Enter 抬起沿调用：Console.as 的 onKeyUp 才是执行命令的
/// 那一下。命中时解除记录；下一次真正用来执行命令的回车抬起不会被吞。
[[nodiscard]] auto ShouldSwallowCompositionCommitKey() -> bool;

} // namespace Skyrim
} // namespace Ime
