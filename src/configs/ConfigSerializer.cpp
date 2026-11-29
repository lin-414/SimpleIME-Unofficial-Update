//
// Created by jamie on 2026/1/14.
//
#include "configs/ConfigSerializer.h"

#include "configs/configuration.h"
#include "imguiex/ErrorNotifier.h"
#include "log.h"
#include "toml/toml.hpp"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iosfwd>
#include <iterator>
#include <string>
#include <system_error>
#include <type_traits>
#include <vector>

namespace Ime::ConfigSerializer
{
namespace
{

constexpr auto KEY_SHORTCUT = "shortcut";

// Section keys
constexpr auto KEY_SECTION_CORE       = "core";
constexpr auto KEY_SECTION_RESOURCES  = "resources";
constexpr auto KEY_SECTION_APPEARANCE = "appearance";
constexpr auto KEY_SECTION_INPUT      = "input";
constexpr auto KEY_SECTION_LOGGING    = "logging";

// Core keys
constexpr auto KEY_ENABLE_TSF                        = "enable_tsf";
constexpr auto KEY_ENABLE_MOD                        = "enable_mod";
constexpr auto KEY_FIX_INCONSISTENT_TEXT_ENTRY_COUNT = "fix_inconsistent_text_entry_count";
constexpr auto KEY_AUTO_TOGGLE_KEYBOARD              = "auto_toggle_keyboard";
constexpr auto KEY_SWITCH_ENGLISH_LAYOUT_ON_DISABLE  = "switch_english_layout_on_disable";
constexpr auto KEY_DEFAULT_INPUT_METHOD              = "default_input_method";
constexpr auto KEY_REAPPLY_DEFAULT_INPUT_METHOD       = "reapply_default_input_method_on_enable";
constexpr auto KEY_FORCE_DPI_AWARENESS               = "force_dpi_awareness";

// Logging keys
constexpr auto KEY_LOG_LEVEL       = "level";
constexpr auto KEY_LOG_FLUSH_LEVEL = "flush_level";

// Resources keys
constexpr auto KEY_TRANSLATION_DIR = "translation_dir";
constexpr auto KEY_FONTS           = "fonts";

// Appearance keys
constexpr auto KEY_ZOOM                     = "zoom";
constexpr auto KEY_LANGUAGE                 = "language";
constexpr auto KEY_THEME_STYLE              = "theme_style";
constexpr auto KEY_THEME_SOURCE_COLOR       = "theme_source_color";
constexpr auto KEY_THEME_DARK_MODE          = "theme_dark_mode";
constexpr auto KEY_THEME_CONTRAST_LEVEL     = "theme_contrast_level";
constexpr auto KEY_ERROR_DISPLAY_DURATION   = "error_display_duration";
constexpr auto KEY_VERTICAL_CANDIDATE_LIST  = "vertical_candidate_list";
constexpr auto KEY_AUTO_TOGGLE_LANGUAGE_BAR = "auto_toggle_language_bar";

// Input keys
constexpr auto KEY_ENABLE_UNICODE_PASTE   = "enable_unicode_paste";
constexpr auto KEY_CONSOLE_HISTORY        = "console_history";
constexpr auto KEY_CONSOLE_HISTORY_LIMIT  = "console_history_limit";
constexpr auto KEY_KEEP_IME_OPEN          = "keep_ime_open";
constexpr auto KEY_POS_UPDATE_POLICY      = "pos_update_policy";
constexpr auto KEY_UI_PLATFORM_SUPPORT       = "ui_platform_support";
// Pre-rename spelling of the same switch (it was meridian_support while the
// Meridian UI backend still existed); read-only alias, never written.
constexpr auto KEY_UI_PLATFORM_SUPPORT_LEGACY = "meridian_support";
constexpr auto KEY_PRISMA_AVOIDANCE       = "prisma_avoidance";
constexpr auto KEY_SKSEMF_SUPPORT         = "skse_menu_framework_support";
constexpr auto KEY_IMGUI_SURFACE_INPUT    = "imgui_surface_input";
constexpr auto KEY_PAUSE_FOR_SETTINGS     = "pause_game_while_settings_open";
constexpr auto KEY_SUPPRESS_INPUT         = "suppress_input_while_typing";
constexpr auto KEY_LAST_NATIVE_CONVERSION = "last_native_conversion";
constexpr auto KEY_LAST_CONVERSION_MODE   = "last_conversion_mode";

//! @brief Format the configuration to a TOML string with comments for better readability.
//! May throw `toml::exception` if the configuration contains unsupported types or values.
auto FormatConfigurationToToml(const Configuration &configuration) -> std::string
{
    using Comments = std::vector<std::string>;

    const Comments shortcutComment = {
        " 快捷键配置，格式: <key> 或 <modifier(s)> + <key>，多个部分用 '+' 分隔，忽略空格",
        " <key>      : F1-F12, keypad0-9, A-Z, 0-9 等 ImGui 支持的按键名",
        " <modifier> : ctrl, shift, alt, super (可组合)",
        R"( 示例: "F2", "ctrl + A", "ctrl + shift + alt + A")",
        " 注意: 不支持多个普通键组合 (如 A + B)，末尾不能为 '+'；单独的修饰键 (如 \"ctrl\") 也是非法的，非法配置将使用默认值",
        "默认值为 F2"
    };
    const Comments enableTsfComment = {
        " 强烈建议开启，只需要保证您的系统版本大于 Window 8.1(除非您手动将 TSF 关闭了，或者您是某些极简系统). 关闭将使用 Imm32, 支持不如 TSF"
    };
    const Comments enableModComment = {" 是否启用 Mod 功能"};
    const Comments logLevelComment  = {R"( "trace", "debug", "info", "warn", "error", "critical", "off")"};
    const Comments zoomComment      = {" UI缩放倍率，有效值为 0.5 - 2.0, 请使用 0.25 的整数倍", " 可以指定为负数，表示应用当前显示器的缩放倍率"};
    const Comments languageComment  = {
        " 界面语言：auto = 跟随系统语言(默认)；也可写 english / chinese / japanese / korean / russian / german",
        " 把 translate_<name>.toml 放进 interface\\SimpleIME\\ 即可扩展",
    };
    const Comments fixInconsistentTextEntryCountComment = {
        " 罕见的修复开关，打开时: 如果鼠标不可见，但依然存在激活的输入框, Mod 会主动禁用 IME 输入. 因为鼠标不可见通常意味着当前处于正常游戏阶段",
        " 但是如果第三方 Menu 存在激活的输入框，但禁用了鼠标(例如某些极简 UI)，此开关可能会错误的禁用 IME，需要关闭此开关来修复这个问题",
    };
    const Comments autoToggleKeyboardComment = {
        " 自动打开/关闭键盘",
        " 在 IME 激活/关闭的同时打开/关闭键盘(切换本地语言/英文输入状态)",
    };
    const Comments switchEnglishLayoutOnDisableComment = {
        " 禁用 IME 时把输入法切换到英文键盘布局(旧行为，默认关闭)",
        " 开启它能确定地保证游戏拿到原始按键，但语言 profile 是会话级的：任务栏会切成 ENG，",
        " 而且退出游戏后系统不会还原它。关闭时保持你当前的输入法不变，只把它置为英文/关闭态",
        " (等价于自己按一下 Shift 切中英文)",
    };
    const Comments defaultInputMethodComment = {
        " 默认输入法 (默认空 = 不干预，保持你系统当前的输入法)",
        " 填写后，每次进游戏以及每次开启 IME 时都会自动切到这个输入法。",
        " 写法一: 显示名(如 微信输入法 或 拼音)，按名称模糊匹配，重名时取第一个并 WARN 列出候选。",
        " 写法二: tip:{CLSID}/{GUID}[/{langid}]  最精确，例如",
        "   tip:{81D4E9C9-1D3B-41BC-9E6C-4B40BF79E35E}/{FA550B04-5AD7-411F-A5AC-CA038EC515D7}",
        " 不知道填什么: 运行仓库内的 tools/list_input_methods.ps1，它会列出本机所有输入法(中文名+身份串)，",
        " 并可用 -Name / -Select 直接把结果写进本文件；也可从日志 \"Load installed ime\" 行末尾括号中复制。",
        " 填错只会让本功能失效(日志中有 WARN 且会列出全部候选)，不影响正常打字。",
    };
    const Comments reapplyDefaultInputMethodComment = {
        " 每次开启 IME 时是否都要重新切到上面的默认输入法 (默认开启)",
        " 开启: 只要 IME 一启用就确保是默认输入法(包括你在语言栏里手选过别的之后)",
        " 关闭: 只在进游戏(或重新加载配置)时切一次，之后你在语言栏里选的输入法不会被抢回去",
        " 默认输入法留空时本项无意义",
    };
    const Comments forceDpiAwarenessComment = {
        " 进程级 DPI 感知 (默认开启)",
        " Skyrim 本体不声明 DPI 感知，在系统缩放非 100% 的屏幕上，整个游戏画面(包括本 Mod 的设置界面)",
        " 会被系统拉伸渲染，导致字体普遍发虚。开启后 SimpleIME 在游戏创建窗口前将进程声明为 Per-Monitor-V2 感知，",
        " 画面 1:1 渲染，文字恢复锐利，UI 缩放也会跟随显示器真实缩放倍率。",
        " 注意: 开启后窗口模式的游戏窗口不再被放大(在缩放屏幕上看起来变小了)，可将游戏内分辨率调到显示器原生分辨率。",
        " 若因此出现兼容性问题(极少数第三方 Mod 的 UI 坐标异常)，可将此项改为 false 恢复原行为。",
    };
    const Comments uiPlatformSupportComment = {
        " NirnLab UIPlatform 输入支持",
        " 启用后，当 UIPlatform 界面(CEF 渲染，如 SkipQuestNG)获得焦点时自动激活 IME，",
        " 并将上屏文字直接提交到其网页输入框。未安装 NirnLabUIPlatform.dll 时此选项无效果。",
        " (旧版本的 meridian_support 键仍被读取，仅在缺少本键时生效)",
    };
    const Comments prismaAvoidanceComment = {
        " Prisma UI 避让模式",
        " Prisma 界面自带原生输入法处理，此开关打开时 SimpleIME 会在",
        " Prisma 界面持有键盘焦点期间自动让位，避免两套输入法互相抢占。关闭后 SimpleIME",
        " 将无视 Prisma(仅在明确知道后果时才建议关闭)。",
    };
    const Comments skseMenuFrameworkSupportComment = {
        " SKSE Menu Framework 输入支持",
        " 启用后，SKSEMF 界面的文本框聚焦时自动激活 IME，",
        " 并将上屏中文直接注入输入框。未安装 SKSEMenuFramework.dll(或版本低于 3.7)时此选项无效果。",
    };
    const Comments imguiSurfaceInputComment = {
        " 原生 ImGui 界面输入支持",
        " 部分模组界面用自己的 Dear ImGui 直接画在画面里，",
        " 不走 Scaleform，因此没有可供我们写入的输入框。这类界面收字有两条互不相通的通道：",
        " 一类把 Scaleform 字符事件转进自己的 ImGui(Modex)，另一类只读引擎输入事件(Tailor)。",
        " 认出这类界面后 SimpleIME 会先问它收哪条，再按对应通道投递上屏文字；走引擎通道的",
        " 投递前先退格抹掉组字期间被引擎原样读进字面的拼音字母。普通游戏菜单不受影响。",
    };
    const Comments pauseForSettingsComment = {
        " 设置窗口打开时暂停游戏",
        " 默认关闭。开启后只有\"设置窗在屏幕上\"期间游戏才暂停，关掉即恢复，改动立即生效。",
        " 注意 RE::UI 的暂停计数会被一些模组界面当作\"自己已失效\"的信号（如 Tailor 3.x 的原生",
        " ImGui 界面），设置窗开着时它们会被关闭；若此时正由某个模组界面持有文本输入",
        " （SKSE Menu Framework 文本框、原生 ImGui 输入框等），本 Mod 会先让出暂停。",
    };
    const Comments suppressInputComment = {
        " 输入时屏蔽游戏输入流",
        " 开启后，文本输入框拥有键盘期间不生成任何游戏输入事件(键盘/鼠标/手柄)，",
        " PgUp/PgDn 等按键不会触发其它模组的快捷键。IME 通过 ImeWnd 接收按键，不受影响。",
        " 这是外部 Typing Mode 模组的内置等价物；默认开启。",
    };

    const Comments consoleHistoryComment = {
        " 控制台命令历史跨会话保留",
        " 开启后：控制台打开时把文件里的历史灌进引擎的 Commands 数组，关闭时写回文件。",
        " 文件放在 My Games\\Skyrim Special Edition\\SKSE\\SimpleIMEConsoleHistory.txt，",
        " 用自己的名字，不与 po3_ConsolePlusPlus 的历史文件互相覆盖。默认开启。",
        " 若还装着 po3_ConsolePlusPlus：本模组已自带控制台粘贴与命令历史，请卸载它，",
        " 保持只有一个主人（两个都装会各自粘一次、各自写一份历史）。",
    };
    const Comments consoleHistoryLimitComment = {
        " 历史保留条数(默认 50)，超出时丢最旧的。",
    };
    const Comments lastNativeConversionComment = {
        " 运行时缓存，非用户配置：游戏内最后观察到的 中/英 输入状态(true=中文)",
        " 由 Mod 在每次保存配置时自动更新，用于下次启动游戏时语言栏的初始显示。",
        " 微信等输入法不通过系统接口公布中/英状态，没有这个缓存时首次进入输入框无法预判。",
        " 已被 last_conversion_mode 取代（完整模式值），仅用于读取旧配置。请勿手动修改。",
    };
    const Comments lastConversionModeComment = {
        " 运行时缓存，非用户配置：游戏内最后确认的完整输入模式(十六进制)，如 0x9=ひらがな、0x8=全角英数",
        " -1 表示尚未记录。下次启动时据此恢复完整模式（含全角/罗马字标志），",
        " 旧的 last_native_conversion 只记录 中/英 一位，会丢掉这些标志。请勿手动修改。",
    };
    const Comments logFlushLevelComment = {
        " 达到此级别及以上的日志立即写入磁盘，低于它的先留在缓冲区；可选值与 level 相同",
        " 排查崩溃或冻结时临时改为 trace 可让日志实时落盘，日常保持 info",
        " 设置界面的高级页也能改，改完立即生效",
    };
    const Comments fontPathListComment = {
        " [可选] 用于 SimpleIME 的字体文件路径列表，支持 ttf 和 otf 格式，Mod 会按照列表顺序加载字体并合并到一起",
        " 如果列表为空或所有字体文件都无效，将使用系统默认字体",
        " 示例: [\"C:/Windows/Fonts/simhei.ttf\", \"C:/Windows/Fonts/seguiemj.ttf\"]"
    };

    const toml::table logging{
        {KEY_LOG_LEVEL,       {configuration.logging.level, logLevelComment}     },
        {KEY_LOG_FLUSH_LEVEL, {configuration.logging.flushLevel, logFlushLevelComment}},
    };

    const toml::table core{
        {{KEY_SHORTCUT, {configuration.shortcut, shortcutComment}},
         {KEY_ENABLE_TSF, {configuration.enableTsf, enableTsfComment}},
         {KEY_ENABLE_MOD, {configuration.enableMod, enableModComment}},
         {KEY_FIX_INCONSISTENT_TEXT_ENTRY_COUNT, {configuration.fixInconsistentTextEntryCount, fixInconsistentTextEntryCountComment}},
         {KEY_AUTO_TOGGLE_KEYBOARD, {configuration.autoToggleKeyboard, autoToggleKeyboardComment}},
         {KEY_SWITCH_ENGLISH_LAYOUT_ON_DISABLE, {configuration.switchEnglishLayoutOnDisable, switchEnglishLayoutOnDisableComment}},
         {KEY_DEFAULT_INPUT_METHOD, {configuration.defaultInputMethod, defaultInputMethodComment}},
         {KEY_REAPPLY_DEFAULT_INPUT_METHOD, {configuration.reapplyDefaultInputMethodOnEnable, reapplyDefaultInputMethodComment}},
         {KEY_FORCE_DPI_AWARENESS, {configuration.forceDpiAwareness, forceDpiAwarenessComment}},
         {KEY_SECTION_LOGGING, logging}}
    };
    const toml::table resources{
        {KEY_TRANSLATION_DIR, {configuration.resources.translationDir, {" 翻译文件目录"}}},
        {KEY_FONTS,           {configuration.resources.fontPathList, fontPathListComment}},
    };

    toml::value sourceColor          = {configuration.appearance.themeSourceColor, {" RGB 颜色, 不包含 alpha"}};
    sourceColor.as_integer_fmt().fmt = toml::integer_format::hex;
    const toml::table appearance{
        {KEY_ZOOM,                     {configuration.appearance.zoom, zoomComment}                                                    },
        {KEY_LANGUAGE,                 {configuration.appearance.language, languageComment}                                             },
        {KEY_THEME_STYLE,              {configuration.appearance.themeStyle, {R"( 主题样式，默认 "default" 固定配色; 在主题构建器自定义主题颜色后自动变为 "material")"}}},
        {KEY_THEME_SOURCE_COLOR,       sourceColor                                                                                     },
        {KEY_THEME_DARK_MODE,          configuration.appearance.themeDarkMode                                                          },
        {KEY_THEME_CONTRAST_LEVEL,     {configuration.appearance.themeContrastLevel, {" 对比度，-1.0 - 1.0，默认值为 0.0"}}            },
        {KEY_ERROR_DISPLAY_DURATION,   {configuration.appearance.errorDisplayDuration, {" 错误信息显示持续时间 (秒)，-1 为不自动关闭"}}},
        {KEY_VERTICAL_CANDIDATE_LIST,  {configuration.appearance.verticalCandidateList, {" 垂直显示候选词列表"}}                       },
        {KEY_AUTO_TOGGLE_LANGUAGE_BAR, {configuration.appearance.autoToggleLanguageBar, {" IME 激活/隐藏的同时，自动激活/隐藏语言栏"}} },
    };
    const toml::table input{
        {KEY_ENABLE_UNICODE_PASTE, configuration.input.enableUnicodePaste},
        {KEY_CONSOLE_HISTORY,      {configuration.input.consoleHistory, consoleHistoryComment}},
        {KEY_CONSOLE_HISTORY_LIMIT, {configuration.input.consoleHistoryLimit, consoleHistoryLimitComment}},
        {KEY_KEEP_IME_OPEN,        configuration.input.keepImeOpen       },
        {KEY_POS_UPDATE_POLICY,    configuration.input.posUpdatePolicy   },
        {KEY_UI_PLATFORM_SUPPORT,  {configuration.input.uiPlatformSupport, uiPlatformSupportComment}},
        {KEY_PRISMA_AVOIDANCE,     {configuration.input.prismaAvoidance, prismaAvoidanceComment}},
        {KEY_SKSEMF_SUPPORT,       {configuration.input.skseMenuFrameworkSupport, skseMenuFrameworkSupportComment}},
        {KEY_IMGUI_SURFACE_INPUT,  {configuration.input.imguiSurfaceInput, imguiSurfaceInputComment}},
        {KEY_PAUSE_FOR_SETTINGS,   {configuration.input.pauseGameWhileSettingsOpen, pauseForSettingsComment}},
        {KEY_SUPPRESS_INPUT,       {configuration.input.suppressInputWhileTyping, suppressInputComment}},
        {KEY_LAST_NATIVE_CONVERSION, {configuration.input.lastNativeConversion, lastNativeConversionComment}},
        {KEY_LAST_CONVERSION_MODE, {configuration.input.lastConversionMode, lastConversionModeComment}},
    };
    const toml::value tomlTable = {
        toml::table{
                    {KEY_SECTION_CORE, core},
                    {KEY_SECTION_RESOURCES, resources},
                    {KEY_SECTION_APPEARANCE, appearance},
                    {KEY_SECTION_INPUT, input},
                    }
    };

    return toml::format(tomlTable);
}

/// Strictly-typed key reader. toml::find_or swallows type mismatches into the
/// default, making a mistyped key indistinguishable from an absent one; here
/// a present-but-wrong value is warned about, collected and ignored.
template <typename T>
auto findAndSetStrict(toml::value &tomlTable, const char *key, T &value, std::vector<std::string> &ignoredKeys) -> void
{
    if (!tomlTable.contains(key))
    {
        return; // absent: the default stays
    }
    auto &node = tomlTable.at(key);
    if constexpr (std::is_same_v<T, bool>)
    {
        if (node.is_boolean())
        {
            value = node.as_boolean();
            return;
        }
    }
    else if constexpr (std::is_integral_v<T>)
    {
        if (node.is_integer())
        {
            value = static_cast<T>(node.as_integer());
            return;
        }
    }
    else if constexpr (std::is_floating_point_v<T>)
    {
        // toml11 is strictly typed: a bare `zoom = 1` is an integer, so the
        // floating fields also accept integers.
        if (node.is_floating())
        {
            value = static_cast<T>(node.as_floating());
            return;
        }
        if (node.is_integer())
        {
            value = static_cast<T>(node.as_integer());
            return;
        }
    }
    else if constexpr (std::is_same_v<T, std::string>)
    {
        if (node.is_string())
        {
            value = node.as_string();
            return;
        }
    }
    else if constexpr (std::is_same_v<T, std::vector<std::string>>)
    {
        if (node.is_array() && std::ranges::all_of(node.as_array(), [](const auto &element) { return element.is_string(); }))
        {
            value = toml::get<std::vector<std::string>>(node);
            return;
        }
    }
    logger::warn("config key {} has unexpected type, ignoring user value", key);
    ignoredKeys.emplace_back(key);
}

auto ParseConfigurationFromToml(toml::value &rawToml, std::vector<std::string> *ignoredKeysOut) -> Configuration
{
    std::vector<std::string> ignoredKeys;
    auto apply = [&ignoredKeys](auto &tomlTable, const char *key, auto &value) -> void {
        findAndSetStrict(tomlTable, key, value, ignoredKeys);
    };
    Configuration config = GetDefaultConfiguration();
    if (rawToml.contains(KEY_SECTION_CORE))
    {
        auto &coreToml = rawToml[KEY_SECTION_CORE];
        apply(coreToml, KEY_SHORTCUT, config.shortcut);
        apply(coreToml, KEY_ENABLE_TSF, config.enableTsf);
        apply(coreToml, KEY_ENABLE_MOD, config.enableMod);
        apply(coreToml, KEY_FIX_INCONSISTENT_TEXT_ENTRY_COUNT, config.fixInconsistentTextEntryCount);
        apply(coreToml, KEY_AUTO_TOGGLE_KEYBOARD, config.autoToggleKeyboard);
        apply(coreToml, KEY_SWITCH_ENGLISH_LAYOUT_ON_DISABLE, config.switchEnglishLayoutOnDisable);
        apply(coreToml, KEY_DEFAULT_INPUT_METHOD, config.defaultInputMethod);
        apply(coreToml, KEY_REAPPLY_DEFAULT_INPUT_METHOD, config.reapplyDefaultInputMethodOnEnable);
        apply(coreToml, KEY_FORCE_DPI_AWARENESS, config.forceDpiAwareness);
        if (coreToml.contains(KEY_SECTION_LOGGING))
        {
            auto &loggingToml = coreToml[KEY_SECTION_LOGGING];
            apply(loggingToml, KEY_LOG_LEVEL, config.logging.level);
            apply(loggingToml, KEY_LOG_FLUSH_LEVEL, config.logging.flushLevel);
        }
    }

    if (rawToml.contains(KEY_SECTION_RESOURCES))
    {
        auto &resourcesToml = rawToml[KEY_SECTION_RESOURCES];
        apply(resourcesToml, KEY_TRANSLATION_DIR, config.resources.translationDir);
        apply(resourcesToml, KEY_FONTS, config.resources.fontPathList);
    }

    if (rawToml.contains(KEY_SECTION_APPEARANCE))
    {
        auto &appearanceToml = rawToml[KEY_SECTION_APPEARANCE];
        apply(appearanceToml, KEY_ZOOM, config.appearance.zoom);
        apply(appearanceToml, KEY_LANGUAGE, config.appearance.language);
        apply(appearanceToml, KEY_THEME_STYLE, config.appearance.themeStyle);
        apply(appearanceToml, KEY_THEME_SOURCE_COLOR, config.appearance.themeSourceColor);
        apply(appearanceToml, KEY_THEME_DARK_MODE, config.appearance.themeDarkMode);
        apply(appearanceToml, KEY_THEME_CONTRAST_LEVEL, config.appearance.themeContrastLevel);
        apply(appearanceToml, KEY_ERROR_DISPLAY_DURATION, config.appearance.errorDisplayDuration);
        apply(appearanceToml, KEY_VERTICAL_CANDIDATE_LIST, config.appearance.verticalCandidateList);
        apply(appearanceToml, KEY_AUTO_TOGGLE_LANGUAGE_BAR, config.appearance.autoToggleLanguageBar);
    }

    if (rawToml.contains(KEY_SECTION_INPUT))
    {
        auto &input = rawToml[KEY_SECTION_INPUT];
        apply(input, KEY_ENABLE_UNICODE_PASTE, config.input.enableUnicodePaste);
        apply(input, KEY_CONSOLE_HISTORY, config.input.consoleHistory);
        apply(input, KEY_CONSOLE_HISTORY_LIMIT, config.input.consoleHistoryLimit);
        apply(input, KEY_KEEP_IME_OPEN, config.input.keepImeOpen);
        apply(input, KEY_POS_UPDATE_POLICY, config.input.posUpdatePolicy);
        apply(input, KEY_UI_PLATFORM_SUPPORT, config.input.uiPlatformSupport);
        if (!input.contains(KEY_UI_PLATFORM_SUPPORT))
        {
            // Honour a config written before the rename: the switch used to be
            // meridian_support, and a user who turned it off must stay off.
            apply(input, KEY_UI_PLATFORM_SUPPORT_LEGACY, config.input.uiPlatformSupport);
        }
        apply(input, KEY_PRISMA_AVOIDANCE, config.input.prismaAvoidance);
        apply(input, KEY_SKSEMF_SUPPORT, config.input.skseMenuFrameworkSupport);
        apply(input, KEY_IMGUI_SURFACE_INPUT, config.input.imguiSurfaceInput);
        apply(input, KEY_PAUSE_FOR_SETTINGS, config.input.pauseGameWhileSettingsOpen);
        apply(input, KEY_SUPPRESS_INPUT, config.input.suppressInputWhileTyping);
        apply(input, KEY_LAST_NATIVE_CONVERSION, config.input.lastNativeConversion);
        apply(input, KEY_LAST_CONVERSION_MODE, config.input.lastConversionMode);
    }
    if (ignoredKeysOut != nullptr)
    {
        *ignoredKeysOut = std::move(ignoredKeys);
    }
    return config;
}

/// A config that failed to parse is about to be replaced by the defaults on
/// the next save (the conversion-mode stamp saves every session). Preserve
/// the raw bytes beside it so hand edits can be recovered — encoding is the
/// usual culprit (a GBK Notepad edit is what toml++ must reject).
void BackupUnparseableConfiguration(const std::filesystem::path &filePath)
{
    try
    {
        std::ifstream file(filePath, std::ios::binary);
        if (!file)
        {
            return;
        }
        const std::string raw{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>{}};
        std::filesystem::path backupPath = filePath;
        backupPath += ".broken.bak";
        std::ofstream backup(backupPath, std::ios::binary | std::ios::trunc);
        if (!backup)
        {
            logger::warn("Could not open {} to preserve the unparseable configuration", backupPath.generic_string());
            return;
        }
        backup.write(raw.data(), static_cast<std::streamsize>(raw.size()));
        logger::warn("The unparseable configuration was preserved at {} before the defaults take over on the next save",
                     backupPath.generic_string());
    }
    catch (const std::exception &e)
    {
        logger::warn("Unparseable-configuration backup failed: {}", e.what());
    }
}
} // namespace

auto SaveConfiguration(const std::filesystem::path &filePath, const Configuration &configuration) -> bool
{
    // Write to a temp file first, then replace atomically: opening the real
    // file with trunc used to mean a mid-write failure left a truncated
    // (config-losing) file behind. MSVC's filesystem::rename implements
    // POSIX semantics (replaces the target).
    std::filesystem::path tempPath = filePath;
    tempPath += ".tmp";
    bool success = false;
    try
    {
        const auto tomlString = FormatConfigurationToToml(configuration);

        {
            std::ofstream file;
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.open(tempPath, std::ios::out | std::ios::trunc);
            file << tomlString;
        }
        std::error_code renameError;
        std::filesystem::rename(tempPath, filePath, renameError);
        if (renameError)
        {
            logger::warn("Atomic config replace failed ({}), falling back to a direct write.", renameError.message());
            std::ofstream file;
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.open(filePath, std::ios::out | std::ios::trunc);
            file << tomlString;
            // The direct write superseded the temp file; drop it so a rename
            // that keeps failing cannot litter a .tmp next to every save.
            std::error_code removeError;
            std::filesystem::remove(tempPath, removeError);
        }
        logger::info("Configuration saved successfully to {}", filePath.generic_string());
        success = true;
    }
    catch (const std::ios_base::failure &e)
    {
        logger::error("File IO error while saving configuration: {}", e.what());
    }
    catch (toml::exception &exception)
    {
        logger::error("Parse configuration failed! Can't save configuration: {}", exception.what());
    }
    catch (const std::exception &e)
    {
        logger::error("Unknown error during serialization: {}", e.what());
    }
    if (!success)
    {
        // Best effort: a failed rename leaves the temp file behind, and a
        // failed write leaves a partial one.
        std::error_code removeError;
        std::filesystem::remove(tempPath, removeError);
        ErrorNotifier::GetInstance().Error("Failed to save the configuration");
    }
    return success;
}

auto LoadConfiguration(const std::filesystem::path &filePath) -> Configuration
{
    try
    {
        auto tomlValue = toml::parse(filePath);
        return ParseConfigurationFromToml(tomlValue, nullptr);
    }
    catch (toml::exception &exception)
    {
        logger::error("Parse configuration failed! Fallback to default configuration: {}", exception.what());
        BackupUnparseableConfiguration(filePath);
    }
    return GetDefaultConfiguration();
}

auto ValidateConfiguration(const std::filesystem::path &filePath) -> ConfigStatus
{
    std::error_code ec;
    if (!std::filesystem::exists(filePath, ec))
    {
        return {.kind = ConfigStatusKind::NotFound, .detail = {}};
    }
    try
    {
        auto                     tomlValue = toml::parse(filePath);
        std::vector<std::string> ignoredKeys;
        (void)ParseConfigurationFromToml(tomlValue, &ignoredKeys);
        return {.kind = ConfigStatusKind::Ok, .detail = {}, .ignoredKeys = std::move(ignoredKeys)};
    }
    catch (toml::exception &exception)
    {
        return {.kind = ConfigStatusKind::ParseError, .detail = exception.what()};
    }
    catch (const std::exception &e)
    {
        return {.kind = ConfigStatusKind::ParseError, .detail = e.what()};
    }
}

} // namespace Ime::ConfigSerializer
