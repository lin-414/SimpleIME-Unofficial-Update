#include "console/ConsolePaste.h"

#include "ImeApp.h"
#include "core/State.h"
#include "log.h"

#include <RE/C/Console.h>
#include <RE/G/GFxMovie.h>
#include <RE/G/GFxMovieView.h>
#include <RE/G/GFxValue.h>
#include <RE/U/UI.h>
#include <SKSE/SKSE.h>

#include <Windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cwctype>
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

namespace Ime::Console::Paste
{
namespace
{
/// 控制台输入行。AE 1.6.1170 上这两条路径由 po3_ConsolePlusPlus 验证过。
constexpr auto kTextPath  = "_global.Console.ConsoleInstance.CommandEntry.text";
constexpr auto kCaretPath = "_global.Console.ConsoleInstance.CommandEntry.caretIndex";

/// 控制台菜单是否开着。游戏线程（菜单事件）写，IME 线程（入队前判断）读。
std::atomic_bool s_consoleOpen{false};

/// 同一次 Ctrl+V 可能来两三条消息：输入 sink 的 ButtonEvent、ImeWnd 的 WM_CHAR
/// 0x16、ImeWnd 的 VK_V。谁先到谁粘，窗口内的其余消息只被吞掉。
constexpr auto               kDedupeWindowMs = 150U;
std::atomic<std::uint64_t>   s_lastPasteTickMs{0};
/// 已排队、等游戏线程执行的那一次粘贴；避免同一帧内排多个 UI 任务。
std::atomic_bool             s_pending{false};

auto WideToUtf8(const std::wstring_view a_text) -> std::string
{
    if (a_text.empty())
    {
        return {};
    }
    const int bytes = ::WideCharToMultiByte(
        CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), nullptr, 0, nullptr, nullptr);
    if (bytes <= 0)
    {
        return {};
    }
    std::string out(static_cast<std::size_t>(bytes), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), out.data(), bytes, nullptr, nullptr);
    return out;
}

auto Utf8ToWide(const std::string_view a_text) -> std::wstring
{
    if (a_text.empty())
    {
        return {};
    }
    const int chars = ::MultiByteToWideChar(
        CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), nullptr, 0);
    if (chars <= 0)
    {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(chars), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), out.data(), chars);
    return out;
}

/// 剪贴板只认 CF_UNICODETEXT：CF_TEXT 是 ANSI，中文到那一步已经按代码页丢字。
auto ReadClipboardUnicode(std::wstring &a_textOut) -> bool
{
    if (IsClipboardFormatAvailable(CF_UNICODETEXT) == FALSE)
    {
        return false;
    }
    // 单次尝试：这条路径在 UI 任务里跑，Sleep 一毫秒就可能跨掉一整帧。
    if (OpenClipboard(nullptr) == FALSE)
    {
        logger::warn("Console paste: cannot open the clipboard (error {}); Ctrl+V falls through", GetLastError());
        return false;
    }
    bool read = false;
    if (const HANDLE handle = GetClipboardData(CF_UNICODETEXT); handle != nullptr)
    {
        if (const auto *const text = static_cast<const wchar_t *>(GlobalLock(handle)); text != nullptr)
        {
            a_textOut = text;
            GlobalUnlock(handle);
            read = true;
        }
    }
    CloseClipboard();
    return read;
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

/// 游戏线程：把剪贴板内容插到控制台输入行的光标处。
auto PasteIntoMovie() -> bool
{
    if (!s_consoleOpen.load(std::memory_order_acquire))
    {
        return false;
    }
    std::wstring clipboard;
    if (!ReadClipboardUnicode(clipboard) || clipboard.empty())
    {
        logger::debug("Console paste: no Unicode clipboard text; nothing to insert");
        return false;
    }
    const auto movie = ConsoleMovie();
    if (!movie)
    {
        logger::warn("Console paste: the console menu is open but its movie is gone");
        return false;
    }

    RE::GFxValue textValue;
    if (!movie->GetVariable(&textValue, kTextPath) || !textValue.IsString())
    {
        logger::warn("Console paste: cannot read {} (console layout changed?)", kTextPath);
        return false;
    }
    const auto wide = Utf8ToWide(textValue.GetString());

    // 光标位置：查不到就当末尾（控制台刚打开时它可能还没写好）。
    std::size_t caret = wide.size();
    if (RE::GFxValue caretValue; movie->GetVariable(&caretValue, kCaretPath) && caretValue.IsNumber())
    {
        const auto index = caretValue.GetNumber();
        if (index >= 0.0)
        {
            caret = std::min(static_cast<std::size_t>(index), wide.size());
        }
    }

    // 物理 V 偶尔已经被引擎写成字面 v（IME 关着、焦点在游戏窗口时）：和
    // Console++ 一样把光标前那个 v/V 剥掉，但只在它正好在行尾时剥。
    std::size_t prefix = caret;
    if (prefix > 0 && prefix == wide.size() && (wide[prefix - 1] == L'v' || wide[prefix - 1] == L'V'))
    {
        --prefix;
    }

    std::wstring assembled = wide.substr(0, prefix);
    assembled += clipboard;
    assembled += wide.substr(caret);

    const auto utf8 = WideToUtf8(assembled);
    if (!movie->SetVariable(kTextPath, utf8.c_str()))
    {
        logger::warn("Console paste: cannot write {}", kTextPath);
        return false;
    }
    const std::size_t newCaret = prefix + clipboard.size();
    const RE::GFxValue args[2]{static_cast<double>(newCaret), static_cast<double>(newCaret)};
    movie->Invoke("Selection.setSelection", nullptr, args, 2);

    logger::info("Console paste: inserted {} clipboard unit(s), caret -> {}", clipboard.size(), newCaret);
    return true;
}
} // namespace

void OnConsoleMenuOpenClose(const bool a_opening)
{
    s_consoleOpen.store(a_opening, std::memory_order_release);
    if (a_opening && IsConsolePlusPlusLoaded())
    {
        // 两个插件都会粘、都会往 Commands 里灌历史。规则只能由用户定，但至少要让他
        // 在日志里看到这件事，而不是靠"粘了两遍"自己发现。
        static std::atomic_bool s_noted{false};
        if (!s_noted.exchange(true, std::memory_order_relaxed))
        {
            logger::warn(
                "po3_ConsolePlusPlus is loaded: SimpleIME now owns console paste and history itself, so the two would both paste and both "
                "write a history. Uninstall it (or set console_history = false) to keep a single owner"
            );
        }
    }
    if (!a_opening)
    {
        // 关掉的一瞬间把待办标记清掉：下一次开控制台时不该被上一次的残留挡住。
        s_pending.store(false, std::memory_order_release);
    }
}

auto IsConsoleOpen() -> bool
{
    return s_consoleOpen.load(std::memory_order_acquire);
}

auto IsConsolePlusPlusLoaded() -> bool
{
    // 缓存在第一次问的时候：SKSE 插件在启动期全部加载完毕，之后只会有卸载，不影响本判断。
    static const bool loaded = [] {
        const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
        if (snapshot == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        MODULEENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        bool found   = false;
        if (Module32FirstW(snapshot, &entry) != FALSE)
        {
            do
            {
                std::wstring name = entry.szModule;
                std::transform(name.begin(), name.end(), name.begin(), [](const wchar_t a_char) {
                    return static_cast<wchar_t>(std::towlower(a_char));
                });
                if (name == L"po3_consoleplusplus.dll")
                {
                    found = true;
                    break;
                }
            } while (Module32NextW(snapshot, &entry) != FALSE);
        }
        CloseHandle(snapshot);
        return found;
    }();
    return loaded;
}

auto Available() -> bool
{
    const auto &settings = ImeApp::GetInstance().GetSettings();
    if (!settings.input.enableUnicodePaste)
    {
        return false;
    }

    if (!s_consoleOpen.load(std::memory_order_acquire))
    {
        return false;
    }
    // 组字期间 Ctrl+V 归 TIP（取消/粘贴预编辑串），不是粘到控制台。
    return Core::State::GetInstance().NotHas(Core::State::IN_COMPOSING);
}

auto QueuePaste(const char *a_trigger) -> bool
{
    if (!Available())
    {
        return false;
    }
    const std::uint64_t now  = GetTickCount64();
    const std::uint64_t last = s_lastPasteTickMs.load(std::memory_order_relaxed);
    if (last != 0 && now - last <= kDedupeWindowMs)
    {
        return true; // 同一次 Ctrl+V 的另一条消息
    }
    s_lastPasteTickMs.store(now, std::memory_order_relaxed);

    auto *tasks = SKSE::GetTaskInterface();
    if (tasks == nullptr)
    {
        logger::warn("Console paste: SKSE task interface unavailable; Ctrl+V falls through");
        return false;
    }
    if (s_pending.exchange(true, std::memory_order_acq_rel))
    {
        return true; // 已经排了一次，同一个按键不重复排
    }
    tasks->AddUITask([] {
        s_pending.store(false, std::memory_order_release);
        if (!Available())
        {
            logger::debug("Console paste: the console closed (or the mode changed) before the UI task ran");
            return;
        }
        (void)PasteIntoMovie();
    });
    logger::info("Ctrl+V ({}): handed the clipboard to the console paste path", a_trigger);
    return true;
}

void NoteCtrlVPressed(const char *a_trigger)
{
    (void)QueuePaste(a_trigger);
}
}
