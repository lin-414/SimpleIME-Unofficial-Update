# 3.4.0-beta

> **测试版，已过实机。** 离线：单测 182/182、Node 注入脚本测试、Release 构建。
> 实机（2026-11-26，控制台 + SKSE Menu Framework ImGui 字段 + Modex ImGui 字段，中文）：
> 组字/候选/上屏、中英切换、模式记忆、进出控制台全部通过；详见 `docs/VALIDATION.md`。
>
> 版本说明：3.4.1-beta 与 3.4.2-beta 是中间测试版本，其中 3.4.1 的修复已撤回。
> **本 3.4.0-beta 包 = 3.4.2 的代码**（含正确的修复），版本资源回到 3.4.0-beta。

## 主题：从"逐个框架适配"转向"一条契约 + 统一回声"

3.3.x 的适配方式是"每加一个界面框架写一个桥"。本版不再增加桥，而是引入一条对外契约与一个统一的字符回声中枢，
让新界面不必等 SimpleIME 发版，也让已有桥不再各自维护回声补偿。

### 键盘所有权与回声仲裁（T1）

- 引擎在 IME 之前从物理键盘生成 `RE::CharEvent`，同一按键在引擎队列里总多一份；提交文字也推进同一个队列。
  新增 `include/utils/CharEchoLogic.h` 与 `CharEchoRegistry`：投递时登记码点，分发钩子里把未登记的可见字符
  CharEvent 中和（`Hooks::InputDispatchHook::NeutralizeCharEcho`）。
- 直通投递恢复为恒转发（`CharDelivery::ShouldForwardPassthroughChar` 删除）；`SendUiString` 的
  `eraseLetters` 归零。这关掉了 `VALIDATION.md` 里挂着的"自绘 ImGui 宿主直通 ASCII 双打"。
- 控制字符不动；ButtonEvent 完全不受影响（方向键/回车/退格照常到达宿主）。

### InputHost 契约 v1（T3）与参考宿主（T4）

- `include/sdk/SimpleIMEContract.h`：纯 C，attach / detach / tick / refresh + 4 个能力位。
  导出符号 `SimpleIME_GetInputHostApi`（唯一新增导出）。
- `HostRegistry`：8 槽；IME 线程入队 → 游戏线程逐帧调 `commit`；500 ms 无 tick 或模块卸载即失效。
- 契约宿主通过 `tick(focused=1)` 即可激活 IME，无需自己调 `AllowTextInput`。
- 环境变量 `SIMPLEIME_MOCK_HOST=1` 驱动一个假宿主跑通 attach → tick → commit，日志可验。
- `examples/imgui-host/` 是约 70 行的参考实现。

### 声明宿主自助（T5）与 `hosts.txt`（T11）

- 契约新增 `SIMPLEIME_HOST_CAP_OWNS_TEXT_ENTRY`，宿主可声明"这个文本计数我持有"，泄漏治愈器让路。
- `DeclaredOwnerOfCaller` 换成 `ClassifyCaller`：内置表 / 契约 / `hosts.txt` 三源合并，
  优先级 `hosts.txt` > 契约 > 内置。未声明的第三方认领每模块只报一次 debug。
- `Data/interface/SimpleIME/hosts.txt`：`module | channel | owns_text_entry`，可否决内置表。

### 支持状态细分（T7）与诊断运行时字段（T8）

- `SupportState::Failed` 拆成 `TooOld` / `NegotiationFailed`，落点逐桥区分（Prisma 缺导出 vs 返回 null 是两回事）。
- 诊断串新增：契约宿主行、回声中和/放行计数、外部 ImGui 表面与投递通道、文本计数所有者、
  当前会话（owner + 心跳 + 上次结束原因）、当前 TIP 的 CLSID。

### 会话观测（T12）

- `SessionStatus`：三桥在各自焦点切换与每帧证据处 Acquire/Beat/Release。**只观测，不改拆除时序**——
  三套时序都是实机校准出来的，合并会同时改动三处拆除逻辑且离线测不出来。

### 候选视图共享与 DOM 翻页（T13）

- 标签拆分收成 `include/ime/CandidateLabels.h` 一份（原 C++ 实现 + 注入脚本里的正则）。
- 注入脚本的候选改为 `{n,w}` 对象；DOM 面板新增 `‹ i/c ›` 翻页控件——此前 UIPlatform 会话**无法翻页**。

### TIP 能力声明（T15）

- `include/ime/TipProfileLogic.h` + `tip_profiles.txt`：可声明某输入法"自己会发布转换模式"，
  推断随即让位。内置表只放微软拼音（CLSID 取自配置示例），能力与默认等价——
  本版**不改变任何已知输入法的行为**，因为 Google/微信的 CLSID 未经实机确认。

### 文档（T9/T10）

- 新增 `docs/INTEGRATION.md`（模组接入指南）与 `docs/SUPPORT-MATRIX.md`（支持矩阵）。
  两份文档的常量均与代码逐一核对过。


## T1 之后的清理（T2）

退格补偿与提交回显记账在 T1 之后恒为 0 / 恒无作用，已整段删除：`SendUiString` 的
`eraseLetters`、`PendingCommit::eraseLetters`/`seq`/`awaitingCommitEcho`、drain 里的退格投递段
与 `eraseFitsThisFrame`、`ImeWnd` 的组字长度退格计算与 `kMaxLeakedLetterErase`、
`g_lastCommitSeq`/`g_nextCommitSeq`/`NoteCommitKeyEcho`、`g_imeAwareHost` 与对
`SimpleIME.ImeAware` 的读取、只剩 `tailor.dll` 一条的 `kForcedHostChannels`/`ForcedChannelOf`。

**特意保留** `SkseMenuFrameworkBridge::NeutralizeRawAscii` 的 ASCII 中和：它是注入侧
`ShouldInjectCodepoint(…, RawAsciiEchoSuppressed())` 的另一半（"补进字段的字符集"必须等于
"被中和的字符集"），并覆盖全局中和拿不到的 `TRANSITION_GRACE_MS`（会话刚建立、IME 尚未启用）。

删除后的 3.4.0-beta 包已实机复测：控制台中文组字上屏、ImGui 字段英文单字母只出现一次、
方向键/回车/退格、模式记忆，行为与删除前一致。

## 离线验证

- 主 DLL：Release 配置构建通过（版本资源 3.4.0-beta）。
- `SimpleIMETest` **181/181**（新增 CharEchoLogic 7 例、HostRegistryLogic 9 例、
  HostDeclarationsLogic 7 例、SessionStatusLogic 3 例、CandidateLabels 5 例、
  TipProfileLogic 6 例、UIPlatform page 负载 2 例）。
- `node test/UIPlatformBridge.cjs` 全绿（含翻页控件与单页无控件断言）。

## 待实机（本版的验收线）

1. 控制台：中文一句（拼音不进字段）、英文 `abc`（单字母）、方向键/退格（编辑键不受影响）；
2. SKSEMF 字段与 Tailor 改名框：同样三项；
3. `SIMPLEIME_MOCK_HOST=1`：日志出现 `InputHost attached` 与 `MockHost: commit received`；
4. 设置页"复制诊断信息"：状态 token、回声计数、Session 行、TIP CLSID 四项齐全；
5. 若有 UIPlatform / Prisma 界面：多页候选可点 `‹ ›`。

任何一项不符，日志（`SKSE/SimpleIME.log`）与诊断串一起贴出即可定位。
