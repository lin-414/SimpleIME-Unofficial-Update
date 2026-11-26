# 3.4.3-beta

> **未发布，已并入 3.4.0-beta。** 这份文件保留为 T2 清理的记录；正式版号仍是 3.4.0-beta。

> 3.4.0-beta 之后的清理版：把 T1 上线后变成死代码的"退格补偿"与提交回显记账整段删掉。
> 行为**不应有任何改变**；离线全绿后才出包。3.4.1-beta / 3.4.2-beta 是中间版本
> （3.4.1 的修复已撤回，3.4.2 是真正的修复），版本号跳过它们以免与日志混淆。

## 删掉的东西（都是 T1 之后恒为 0 或恒无作用的路径）

1. `Skyrim::SendUiString` 的 `eraseLetters` 形参、`PendingCommit::eraseLetters` 字段，以及
   `DrainPendingCommittedText` 里"先发退格再发字符"的整段（含 `MapVirtualKeyW(VK_BACK)` 的
   ButtonEvent 投递与 `eraseFitsThisFrame` 分帧判断）。拼音不再进入宿主字面，这段只可能
   删到玩家真写的字。
2. `ImeWnd` 提交回调里按组字长度算退格的那段（`GetComposingLength()` 调用）与
   `kMaxLeakedLetterErase`。
3. 提交键回显记账：`PendingCommit::seq` / `awaitingCommitEcho`、`g_lastCommitSeq` /
   `g_nextCommitSeq`、`Skyrim::NoteCommitKeyEcho` 整体，以及 `ImeWnd::HandleCharMessage`
   里对它的调用（**丢弃提交键回显的窗口本身保留**——那条仍然必要）。
4. `g_imeAwareHost` 与对 `SimpleIME.ImeAware` 窗口属性的读取：它只服务于"要不要退格"这个
   决定，T1 之后宿主不再需要声明"我自己丢弃组字期字母"。
5. `kForcedHostChannels` 整张表、`ForcedChannelOf` 与 `ForcedHostChannel` 结构：Tailor 改用
   自带原生输入的框架后，表里唯一的 `tailor.dll` 条目成了死数据。

## 特意没删的一段（原 T2 清单里的"NeutralizeRawAscii ASCII 段"）

`SkseMenuFrameworkBridge::NeutralizeRawAscii` 的 ASCII 中和**不是**补丁层冗余，删了会破坏契约：

- 它是注入侧的另一半——`InjectCodepoint` 的闸门是
  `ShouldInjectCodepoint(codepoint, RawAsciiEchoSuppressed())`，"哪些字符由我们补进字段"
  正是由这个判定定义的，两边必须同一套条件；
- 它覆盖分发层拿不到的窗口：全局中和要求 `!ImeDisabled() && TsfFocus()`，而会话刚建立时
  IME 往往还没启用（`TRANSITION_GRACE_MS = 250` 就是为这段准备的），那时只有它能压住回声。

因此保留，并把这条从 T2 清单里划掉（结论：不可删，不是"还没删"）。

## 离线验证

- `SimpleIMETest` 全绿（T2 删除不触及任何纯逻辑头，用例数不变）。
- Release 构建 + cpack，版本资源 `3.4.3-beta`。

## 实机待验（就是 3.4.0-beta 那四条，行为应完全相同）

控制台中文组字与上屏、ImGui 字段英文单字母只出现一次、方向键/回车/退格、模式记忆。
