# 已废弃：ConsolePlusPlus（AE）粘贴补丁说明

**结论：不再需要给 po3_ConsolePlusPlus 打补丁。** SimpleIME 3.4.1 起自己负责控制台的
Ctrl+V 与命令历史（`console/ConsolePaste.cpp`、`console/ConsoleHistory.cpp`），
装本模组就把 Console++ 卸载掉，保持单一主人。

保留这份文档只因为里面的两条**二进制/源码事实**仍然有用，排查别人的控制台问题时能省时间：

## 事实 1：Console++ 1.5.2 的 AE 构建没有粘贴入口

`Manager.cpp` 里注册粘贴输入 sink 的两行被 `#ifndef SKYRIM_SUPPORT_AE` 包住：

```cpp
#ifndef SKYRIM_SUPPORT_AE
    if (settings->enableCopyPaste) { inputMgr->AddEventSink(GetSingleton()); }
#endif
```

粘贴本体（`PasteText`）没有任何 `#ifdef`，所以是"代码在、调用链断"。判定构建类型的
串证据（对本机 DLL 扫描）：

| 检测串 | AE 构建 | SE 构建 |
| --- | --- | --- |
| `You are using a newer version of Skyrim` | 有 | 无 |
| `Loaded in editor, marking as incompatible` | 无 | 有 |
| `Unsupported runtime version` | 无 | 有 |

## 事实 2：它的剪贴板读取只认 CF_TEXT

`detail::GetClipboardText()` 读 `CF_TEXT`（ANSI），中文按当前代码页丢字。若要中文粘贴，
需要 `CF_UNICODETEXT` → `WideCharToMultiByte(CP_UTF8)`，因为控制台输入框是 GFx 文本字段，
`SetVariable(const char*)` 期望 UTF-8。

## 与本模组的分工（现状）

| 场景 | 谁处理 |
| --- | --- |
| 控制台（Console 菜单开）| SimpleIME（直写输入行，与 Win32 焦点无关）|
| 控制台命令历史 | SimpleIME（`My Games\Skyrim Special Edition\SKSE\SimpleIMEConsoleHistory.txt`）|
| RaceMenu / 模组 Scaleform 文本框 | SimpleIME（`enable_unicode_paste`）|
| 原生 ImGui 界面 | 宿主自己的 Ctrl+V |

同时装了 Console++ 时，本模组会在第一次打开控制台时打一条 warn 提醒卸载它。
