# 发布验证清单

> 每个发布版本一节,记录实测环境、
> 已验证项、**明确未验证项**与用户确认记录。发布前必须逐项核对;未验证项要在发布说明中如实声明。

## 约定

- 每节对应一个构建产物(记录 DLL 字节数与 md5,与 build / dist / MO2 三处核对一致)。
- "✅"= 已在真实游戏环境验证;"🧪"= 仅离线测试(单测/构建)通过;"⬜"= 待验证。
- 用户确认一节只有用户本人回复后才能勾选。

## 键盘所有权统一（T1 引擎回声仲裁，未发布）

**改动**：组字期的引擎 `CharEvent` 回声不再由各宿主各自补偿，改由分发钩子统一中和：

- 新增 `include/utils/CharEchoLogic.h`（纯逻辑 + 登记 FIFO）、`CharEchoRegistry.h` 与
  `src/utils/CharEchoRegistry.cpp`（游戏线程单实例，无锁）。
- `DrainPendingCommittedText` 每投一个 `BSInputEventQueue::AddCharEvent` 就 `NoteInjectedChar`。
- `Hooks::InputDispatchHook` 的 thunk 最前面跑 `NeutralizeCharEcho`：`!ImeDisabled() &&
  TsfFocus()` 时，未登记的可打印 CharEvent `keyCode = 0`（控制字符不动；Enter 仍由
  `NeutralizeCompositionCommitKey` 单独处理）。
- 直通恒转发：删 `CharDelivery::ShouldForwardPassthroughChar` 及
  `ImeWnd::HandleCharMessage`、`TextStore::DeliverDirectInsert` 两处调用。
- `SendUiString` 的 EngineEvents 分支 `eraseLetters` 置 0（拼音不再进入宿主字面，再退格
  就是删玩家真写的字）。记账字段保留为死代码，待实机确认后删（T2）。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0（RelWithDebInfo / clang-cl / ninja，含新 TU `CharEchoRegistry.cpp`）；
  产物 5,137,920 字节，md5 `162edb6e4b5e0c61a48fdfa1bec7cd36`（T3 重新链接后已被下节取代）。
- ✅ SimpleIMETest **147/147**（`CharEchoLogicTest` 新增 7 例；删除
  `CharDeliveryPassthroughForward` 1 例）。

### 明确未验证（⬜）

- ⬜ 实机：英文直通单字母（控制台、SKSEMF 字段、Tailor 改名框各一次）。
- ⬜ 实机：组字期拼音不进入宿主字面，提交后字段无残字（替代原退格补偿）。
- ⬜ 实机：ImGui 字段内方向键 / 回车 / 退格仍到达宿主（中和只动 CharEvent，不动 ButtonEvent）。
- ⬜ 实机：IME 关闭（走动 / 战斗）时不干预任何字符事件。
- ⬜ 回归：UIPlatform DOM 面板的 leak strip 仍必要（CEF 自有泄漏路径，不经引擎队列）。

## InputHost 契约 v1（T3，未发布）

**改动**：新增对外契约，自绘文本界面不改 SimpleIME 即可收到上屏文字。

- `include/sdk/SimpleIMEContract.h`（纯 C，可直接拷进别的项目）：描述符、回调块、API 表、
  4 个能力位、`SimpleIME_GetInputHostApi` 声明，以及宿主侧 `SimpleIMEHost_Load`
  （`GetModuleHandleW` + `GetProcAddress` + 结构长度校验）。
- `src/sdk/HostApi.cpp`：唯一新增导出符号（`dumpbin /exports` 确认 ordinal 4）。
- `src/hooks/HostRegistry.cpp` + `HostRegistryLogic.h`：8 槽、mutex；`RouteText`（IME 线程
  入队）→ `DrainPending`（游戏线程逐帧调 commit）；500 ms 不 tick 或模块卸载即失效。
- 接线：`SendUiString` 在设置窗判定之后、三个 bridge 之前；`ImeMenu::PostDisplay` 逐帧
  drain；`BuildDiagnosticsText` 增 `InputHost: ...` 一行；`PluginLoad` 打印契约版本。
- 兼容：`apiVersion` 高于本版拒绝、低于接受；必需长度用 `offsetof + sizeof` 计算。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0；产物 5,155,328 字节，md5 `3e0c1708cc7d95c5bf5242567d77505e`，
  sha256 `e095d5d87206296d…`（T4 重新链接后见下节）。
- ✅ 导出表含 `SimpleIME_GetInputHostApi`。
- ✅ SimpleIMETest **156/156**（新增 `HostRegistryLogicTest` 9 例）。

### 明确未验证（⬜）

- ⬜ 无宿主安装时全链路跳过（`GetModuleHandleW` 返回 NULL）。
- ⬜ 真实宿主实机：attach → tick(focused=1) → 提交中文 → 字段收到一次且仅一次。
- ⬜ 三种失效路径：宿主失焦、宿主 DLL 卸载、宿主 500 ms 不 tick。
- ⬜ 与既有桥并存时的优先级（契约优先于 UIPlatform / Prisma / SKSEMF）。

## InputHost 参考宿主与 mock（T4，未发布）

**改动**：契约的可执行样例与无 UI 自检。

- `src/dev/MockHost.cpp` + `include/dev/MockHost.h`：环境变量 `SIMPLEIME_MOCK_HOST`
  开启（值非 "0" 即 attach 并声明 focused），走真实 attach → tick → RouteText →
  DrainPending → commit 链路，commit 内容打到日志。首帧后每帧仅一次空 token 判断；
  未设变量时零行为。常编译（不打 `#if`），让正常构建覆盖这条路径。
- `ImeMenu::PostDisplay` 每帧调 `Ime::Dev::MockHost::Frame()`。
- `examples/imgui-host/HostExample.cpp` + README：不参与构建的参考实现，附
  ImGui / CEF / Ultralight 三种宿主的映射表。
- 兼容：`apiVersion` 高于本版拒绝、低于接受；必需长度用 `offsetof + sizeof` 计算。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0；产物 5157376 字节，md5 `6c5e1197d26aef1faeaca2768fa9d0ce`，sha256 `d6ddae85c2d7b556…`。
- ✅ SimpleIMETest **156/156**（mock 只做编译覆盖，不新增用例）。

### 明确未验证（⬜）

- ⬜ `SIMPLEIME_MOCK_HOST=1` 实机：日志出现 `InputHost attached` 与
  `MockHost: commit received`。
- ⬜ `SIMPLEIME_MOCK_HOST=0` 实机：attach 但不 focused，提交回落引擎路径。
- ⬜ 真实宿主（自定义 DLL）走 `GetProcAddress` 路线拿到 API 表。

## 声明宿主的契约扩展（T5）与契约宿主激活（T6 子集，未发布）

**改动**：让"界面自己持有引擎文本输入计数"可以由宿主声明，不必再等 SimpleIME 发版。

- 契约新增 `SIMPLEIME_HOST_CAP_OWNS_TEXT_ENTRY`：宿主声明自己调用
  `ControlMap::AllowTextInput` 且调用可能不配对；泄漏治愈器对它让路。
- `Utils.cpp` 的 `DeclaredOwnerOfCaller` 换成 `ClassifyCaller`：一次判定同时覆盖
  内置表 `kDeclaredCountOwners` 与契约声明，返回 `EngineOrSelf / Unlisted / Declared`
  加通道；两类来源共用同一通道编码，`g_declaredCountOwnerChannel` 语义不变。
- 未声明的第三方认领每模块只报一次 debug 日志，内容直接给出判断线索（接契约，或真是
  忘了解除）。
- T6 子集（只增不减）：`IsShouldEnableIme` 增加 `HostRegistry::AnyFocusedHost()`；
  `TargetsSelfDrawnImGuiHost` 与设置窗暂停让位也纳入契约宿主——否则组字期回车会被宿主
  InputText 当作 validate，设置窗暂停会把宿主界面按死。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0；产物 5,163,520 字节，md5 `353f1ba50193b3cb9e358c07fad5f000`，
  sha256 `0fda0f3f47e13967…`。
- ✅ SimpleIMETest **159/159**（新增 3 例：能力位判定、能力位到通道的映射、模块名
  大小写不敏感比较）。

### 明确未验证（⬜）

- ⬜ 契约宿主不调 `AllowTextInput` 时 IME 自动激活与关闭。
- ⬜ 声明 `OWNS_TEXT_ENTRY` 的宿主关闭后，语言栏不再卡在输入中。
- ⬜ 改名的 quickslot（换 DLL 名）接入契约后仍能输入。
- ⬜ 未声明第三方的 debug 日志只出现一次。

## 支持状态细分与诊断运行时字段（T7 / T8，未发布）

**改动**：把"不行"拆成"为什么不行"，并把排查所需的第一手现场放进诊断串。

- `SupportState`：`Failed` 拆成 `TooOld`（宿主存在但低于本版所需接口）与
  `NegotiationFailed`（够新但握手失败）。落点：
  NirnLab 的 API 版本超范围 → `TooOld`；null API / vtable 修补失败 / 未应答 →
  `NegotiationFailed`；Prisma 没有 `RequestPluginAPI` 导出 → `NegotiationFailed`，
  导出存在但返回 null → `TooOld`；SKSEMF 低于 3.7 → `TooOld`。
- 设置界面与诊断串的状态 token 同步为 `too old` / `negotiation failed`。
- 诊断串新增：回声过滤计数（中和 / 放行）、外部 ImGui 表面与其投递通道、契约宿主行、
  文本计数是否由 ImGui 宿主持有。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0；产物 5,166,592 字节，md5 `3f18dbac623a04aafa4ea14cee990a88`，
  sha256 `78ce63ca17ea2d5c…`。
- ✅ SimpleIMETest **159/159**（本次为显示层与计数，无新增用例）。

### 明确未验证（⬜）

- ⬜ 版本过低的 Prisma / SKSEMF 实机显示 `too old`。
- ⬜ 回声计数量级（一次组字约等于拼音字母数）。

## 外置声明表与会话观测（T11 / T12，未发布）

**T11 — hosts.txt**：把内置声明表外置成玩家/作者可改的文件。

- 路径 `Data/interface/SimpleIME/hosts.txt`（与 SimpleIME.toml 同目录），启动时加载一次。
- 格式为行式 `module | channel | owns_text_entry`，不用 TOML：项目里的
  `toml/toml.hpp` 不是标准 toml++ API，为不引入解析风险改行格式（`#` 注释、空行忽略、
  解析不了的行按行号 warn 并跳过）。
- 三源优先级：`hosts.txt` > InputHost 契约声明 > 内置表。`channel` 可单独覆盖；
  `owns_text_entry = false` 可否决内置表（玩家明确知道某个模组不是宿主）。
- 默认不随包分发（避免覆盖玩家已经改过的文件）；示例在 `contrib/config/hosts.txt`。

**T12 — 会话观测**：三个桥的会话生命周期保持原样（各自时序已实机校准），只把
"当前谁持有键盘、多久、心跳多新、上次为什么结束"汇总到一处。

- `src/hooks/SessionStatus.cpp` + `SessionStatusLogic.h`：`Owner` / `EndReason`、
  Acquire / Beat / Release（心跳只对当前 owner 生效，陈旧释放不改状态）。
- 接入：SKSEMF 的会话切换与 `ForceEndSession`、Prisma 的焦点跳变、UIPlatform 的
  `HandleFocusGained` / `HandleFocusLost`；心跳取各桥已有的每帧证据。
- 诊断串新增 `Session: <owner> active for N ms (last beat M ms ago)` 或
  `Session: none (last end: focus lost)`。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0；产物 5,179,904 字节，md5 `fcfd50614a4eb57e18abb370d2048c38`，
  sha256 `4b88e807654b7b17…`。
- ✅ SimpleIMETest **169/169**（hosts.txt 行解析/通道/查找 7 例，会话状态 3 例）。

### 明确未验证（⬜）

- ⬜ hosts.txt 实机：一行 `quickslot.dll | engine | true` 能替代内置表生效。
- ⬜ `owns_text_entry = false` 能否决内置表。
- ⬜ 诊断串的 Session 行在三种宿主下显示正确 owner 与心跳。

## 候选视图共享与 DOM 翻页（T13，未发布）

**改动**：候选标签的拆分与分页信息收成一份，两种渲染器共用。

- 新增 `include/ime/CandidateLabels.h`：`SplitNumber` 把 `"{n}. {word}"` 拆成序号与词。
  ImGui 行改用它（原 `ImeWindow.cpp` 的本地实现删除），注入脚本不再用正则重复同一规则。
- `BuildUiScript` 的候选数组从字符串改为 `{"n":"1","w":"轻甲"}` 对象；新增第 5 个参数
  `pager = {"i":pageIndex,"c":pageCount}`（单页为 `null`）。
- DOM 面板新增翻页控件 `‹ i/c ›`（此前 UIPlatform 会话**无法翻页**）：点击上报
  `<id>:page:-1` / `<id>:page:1`，C++ 侧 `TryParsePagePayload` 解析后调
  `ImeController::ChangeCandidatePage`（与 ImGui 页控件同一动作）。
- 测试替身修正：`test/UIPlatformBridge.cjs` 的 mock 元素改为真实 DOM 语义
  （`textContent` 赋值会移除子节点、读取聚合子节点），否则面板每帧清屏这一行为测不出来。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0；产物 5,185,024 字节，md5 `3bda410d07025639daa9b85d369951a3`，
  sha256 `251f0d5c3ff84ace…`。
- ✅ SimpleIMETest **176/176**（`CandidateLabels` 5 例、page 负载 2 例）。
- ✅ `node test/UIPlatformBridge.cjs` 全绿（含多页控件与单页无控件断言）。

### 明确未验证（⬜）

- ⬜ 实机：UIPlatform 界面多页候选可点击翻页，且 ImGui 候选窗同步翻页。
- ⬜ 实机：序号与词在两套渲染器中的间距/对齐一致。

## TIP 能力声明（T15，未发布）

**改动**：把"该输入法是否发布自己的转换模式"变成可声明的数据，推断只对未知 TIP 兜底。

- `include/ime/TipProfileLogic.h`：能力结构（`inferFromComposition` /
  `nativeFullShapeOnKana` / `compositionLessInsert`）、内置表、`tip_profiles.txt` 行解析
  （5 字段，第四字段为 flag 或名称）。
- `src/ime/TipProfile.cpp`：加载文件、合并查询；`Current()` 取活动 TIP 的 CLSID
  （`ImeWnd::GetActiveLangProfile` 已有 null 保护，退化时返回 DEFAULT_LANG_PROFILE）。
- 接入 `TextStore::ApplyCompositionScriptEvidence` 的两处判定（是否推断、KanaOrHan 是否
  补 FULLSHAPE）；**未知 TIP 行为完全不变**。
- 诊断串新增 `TIP profile: {CLSID} (name)` 或 `(not declared)`。
- 内置表只放微软拼音（CLSID 取自 `contrib/config/SimpleIME.toml` 的示例，不是猜测），
  且其能力与默认等价——本轮不改变任何已知输入法的行为。Google 日本語入力 / 微信的 CLSID
  未经实机确认，不写入代码：错误的 GUID 会把别家输入法的能力套上来，比启发式更糟。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0；产物 5,200,384 字节，md5 `8f6a9d1ebe6edd03d8ed5212690dadae`，
  sha256 `7d95ac0e5dc3c8fd…`。
- ✅ SimpleIMETest **181/181**（`TipProfileLogic` 6 例）。

### 明确未验证（⬜）

- ⬜ 补一条 Google 日本語入力 的 CLSID 后，推断不再覆盖它发布的模式。
- ⬜ `nativeFullShapeOnKana = no` 的日文 TIP 不再被补 FULLSHAPE。
- ⬜ 诊断串显示当前 TIP 的 CLSID 与名称。

## 集成文档与支持矩阵（T9 / T10，未发布）

**改动**：补两份面向外部读者的文档，内容全部对齐代码常量。

- `docs/INTEGRATION.md`：三条接入路径（InputHost 契约 / 原生 Scaleform / 自绘 ImGui）、
  "回声不需要宿主处理"（T1 之后的契约）、候选窗锚点、冲突与互斥、按症状查日志、
  版本策略。
- `docs/SUPPORT-MATRIX.md`：框架 × 协商接口 × 版本门槛 × 配置键 × 降级行为；状态 token
  六态；两个声明表（`hosts.txt` / `tip_profiles.txt`）；实机覆盖矩阵（输入法 × 后端、
  宿主 × 输入法）；已知限制。
- 逐项复核一致：`MIN_FRAMEWORK_VERSION = 3.7`、`IsSupportedApiVersion` 的 major 1–3、
  `Settings::input` 四个开关默认 true、`BridgeStateToken` 六态文本、UIPlatform
  messaging 2250–2253、互斥 DLL `TMS_SIMEtoSKSEMF.dll`。

### 离线（已通过 🧪）

- ✅ 文档常量与代码逐一核对（见上）。
- 本轮仅文档，无构建产物变化：沿用 T15 的 5,200,384 字节 / md5
  `8f6a9d1ebe6edd03d8ed5212690dadae`。

### 明确未验证（⬜）

- ⬜ 文档中的实机矩阵格逐项勾选——与第 4 节共用同一批待验项。

## 3.4.0-beta 测试包（2026-11-26）

> 仅供实机测试：未提交、未打 tag。版本资源与包名均为 3.4.0-beta，源码仍是工作树状态。

**产物**

- `dist/SimpleIME-3.4.0-beta-Release.7z`（1487062 字节）。
- 包内 `SKSE/Plugins/SimpleIME.dll`：Release 构建，**4,412,928 字节**，
  md5 `942875bd2adc8545e8b5a06a30db6d96`，sha256 `c1e0e26f53fe206f…`；
  版本资源 `FileVersion/ProductVersion = 3.4.0-beta`。
- 已核对：解包后的 DLL 与 `build/release-clangcl-ninja-vcpkg/SimpleIME.dll` 字节与 md5 完全一致。
- 包内容：LICENSE、README.md、SKSE/Plugins/SimpleIME.dll、interface/SimpleIME/
  （SimpleIME.toml、六份翻译、lucide-icons.ttf）、third_party/（三份许可）。

**离线（已通过 🧪）**

- ✅ 单测 181/181、`node test/UIPlatformBridge.cjs` 全绿。
- ✅ Release 配置构建（clang-cl + ninja + vcpkg）EXIT 0；cpack 生成 7z。
  构建脚本 `build/_release_340.cmd`；vcpkg 实际路径为 `C:\dev\vcpkg`
  （旧脚本里的 `C:\Users\Administrator\vcpkg` 已被 C 盘清理移除）。

**明确未验证（⬜）**

- 打包当日（2026-11-26 上午）尚无实机结论；同日晚间已实机通过控制台 / SKSEMF 字段 / Modex 字段
  的中文路径，并修掉两处（3.4.1 撤回、3.4.2 语言门）。现状见文末「3.4.0-beta 最终包」一节。

**路径更正（打包时发现）**

- `hosts.txt` / `tip_profiles.txt` 的实际目录是 `Data/interface/SimpleIME/`
  （`utils::GetPluginInterfaceDir()` = `Data/interface/<plugin>`），不是早先文档写的
  `Data/SKSE/Plugins/`。SUPPORT-MATRIX、T11 节、changelog 与两份示例文件均已更正。

## 移除 Meridian UI 支持（MeridianUI.dll / Meridian.View/1）

**改动**：Meridian UI 已停止更新并从发布渠道隐藏，本版去掉该框架的输入支持：

- 删除 `extern/MeridianUI/`（`ViewAPI.h`、`Settings.h`、`LICENSE`）、`include/hooks/MeridianApi.h`、`Meridian.View/1` 的虚表槽 9 钩子与 `Skyrim-Text-Bridge` 互斥闸门、`test/MeridianAbiTest.cpp`（4 项 ABI 测试随之消失）。
- 桥接单元改名：`MeridianBridge` → `UIPlatformBridge`（`Hooks::UIPlatformBridge`）、`MeridianBridgeLogic.h` → `UIPlatformBridgeLogic.h`、`MeridianBridgeScript.h` → `UIPlatformBridgeScript.h`、`test/UIPlatformBridge.cjs`；会话机制只保留 NirnLabUIPlatform 焦点后端，`State()`/`ViewBackendState()` 双后端折叠逻辑删除（设置界面直接读 `NirnLabBridge::State()`）。
- 配置键 `meridian_support` → `ui_platform_support`（仅在新键缺失时回读旧键），设置界面/六语言文案、出厂 TOML、README、Nexus 文案、THIRD-PARTY-NOTICES 同步；`third_party/MeridianUI-LICENSE` 安装项移除（GPL 义务仍由 CommonLibSSE-NG 承担）。

### 离线（已通过 🧪）

- ✅ SimpleIMETest **140/140**（`ctest`；原 144 项 − View/1 ABI/协商 4 项）。
- ✅ `node test/UIPlatformBridge.cjs` 全绿（Unicode、陈旧会话/字段、只读/密码、cancel/blur/iframe、overlay ui/pick/hide）。
- ✅ 主 DLL 编译：`src/` 全部 TU 通过（含 `UIPlatformBridge.cpp`）。

### 明确未验证（⬜）

- ⬜ 实机：装 NirnLabUIPlatform.dll 的 UIPlatform 界面（如 SkipQuestNG）焦点联动、中文上屏、候选浮层与上一版一致。
- ⬜ 旧配置迁移：只带 `meridian_support = false` 的 SimpleIME.toml 升级后仍是关闭态。

## v3.1.7-beta + 中/英模式记忆 + 无组字直写投递 + Caps 模组兼容（2026-10-16，CI 构建）

**改动**：三连用户反馈（① Google 日本語入力半角英数打不出字 → `m_fCompositionActive` + `DeliverDirectInsert`；② Kill Caps Lock NG 失效 → `CharDelivery::IsCapsBlockingModuleName` + `NormalizeCapsCase`，两条按键直通路径共用；③ 记住"上次确认文字时的输入模式" → `State::RememberConversionMode` + 三处上屏盖章 + 会话起点写回），
以及裸 Shift 预测的 revision 判据（第八轮）与一轮审查修复（53 轮：会话起点镜像回弹、死掉的 `MaybeReassertRememberedMode`、revision 的 open/close 盲区、Imm32 后端盖章）。
**产物**：GitHub Release `v3.1.7-beta`（CI 构建，内嵌版本 3.1.7-beta；7z 含 GPL LICENSE 与 README）。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0（内嵌 3.1.7，`__SimpleIMEPlugin.cpp` 的 `REL::Version{3,1,7,0}`；POST_BUILD 已同步 MO2，构建树与 MO2 的 DLL md5 一致 `b664dad1…`，4996608 字节）。
- ✅ SimpleIMETest **71/71**（原 63 + `CharDeliveryLogicTest` 5 例：ASCII 字母判定 / Caps 归一化 / 非字母不动作 / 模组名匹配与不匹配；`ConversionMemoryLogicTest` 3 例：自发布值不算证据 / 只有 NATIVE 位可持久化 / 先验来源优先级）。
- ⚠️ 版本 bump 会触发自动 reconfigure，**必须带 `MO2_MODS_PATH`**（否则 POST_BUILD 同步块静默消失——本轮实测复现，用 `build/_reconfigure.cmd` 重配后恢复）。

### 游戏内（用户确认 ✅）

- ✅ Kill Caps Lock NG 兼容：日志 `Caps Lock toggle blocker detected: KillCapsLockNG.dll`；开着 Caps 打 `A A S A S D` 全部 `normalized to 0x64/0x73/0x61` 转发，Caps 关掉后不再归一化。
- ✅ 裸 Shift 预测不再抢写：首次 Shift 即翻且不闪（日志 6 次 `the IME published its own 中/英 toggle; the prediction stands down`、0 次预测翻显示）。
- ✅ 首次进游戏的语言栏先验：用户确认"问题已解决"（判据日志 `Persisted the last confirmed conversion mode …`）。
- ✅ 中英恢复侧时序（53 轮）：用户"没发现有明显问题"；日志三条判据全过——每次 `IME enabled` 前后 7 行内**无** `Mirrored conversion mode`（会话起点回弹已消除，也不再紧跟 `Re-activated the active input profile`）；8 次镜像逐一对应真实 Shift 切换；`right after the session start` 0 次（= 被测输入法照我们的写入执行，re-assert 是有待触发的保险）。

### 明确未验证（⬜）

- ⬜ **无组字直写投递**（`DeliverDirectInsert`）：整份日志 0 次 `Direct (composition-less) insert`——需要 Google 日本語入力**半角英数**模式才会走这条路径；现有实机轮次用的是微软拼音/微信，未覆盖。Caps 归一化在该路径上的表现同样未覆盖。
- ⬜ **Imm32 后端**（`enable_tsf = false`）的盖章：新增的 `Imm32TextService::StampRememberedConversionModeFromLive` 仅离线编译通过。
- ⬜ 发行版（CI Release 配置 DLL）最终复核：以上任一项在发行版上重跑。

### 已知问题（未修）

- ⬜ 微信输入法不读也不写任何 TSF 隔间 ⇒ 会话起点的模式只能是"我们记住的模式"这一最优猜测；在游戏外改过模式仍会不一致（无系统接口可读，架构固有）。
- ⬜ 任务栏的中/英小标滞后一拍（架构固有：小标在触发刷新的按键进入队列时就读取状态，早于输入法切换与我们的回写；poke / 二次叫醒 / 重新激活 profile 均实测无效）——以本模组自己的语言栏与打字行为为准。
- ⬜ 自绘 ImGui 宿主通道上的直通 ASCII 双打（v3.1.6 起记录，未修）。

## v3.1.6-beta + HDR 浮层 PQ 编码 + SKSEMF 直通 ASCII 投递（2026-10-13，CI 构建）

**改动**：HDR 浮层 PQ 着色器管线（`HdrOverlay` 新模块 + `ImeApp` 接线）、SKSEMF 直通 ASCII 单路径契约（`ShouldInjectCodepoint`）。
**产物**：GitHub Release `v3.1.6-beta`（CI 构建，内嵌版本 3.1.6-beta；7z 含 GPL LICENSE 与 README）。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0（内嵌 3.1.6-beta；POST_BUILD 已同步 MO2，构建树与 MO2 的 DLL md5 一致 `ece02445…`）。
- ✅ SimpleIMETest **63/63**（新增 SKSEMF 注入契约 2 例、HDR 逻辑 11 例——含用 D3DCompile 真实编译 PQ 着色器）。
- ✅ Node 直测内嵌桥脚本（`test/MeridianBridge.cjs`）全绿。

### 游戏内（两项均用户确认 ✅；发行版复核待做 ⬜）

- ✅ HDR 浮层颜色：社区着色器 "HDR Display" 开启时候选栏不再过曝，颜色与引擎 UI 一致（用户确认"颜色没问题了"；日志锚点 `[HDR] overlay color transform active: HDR10/PQ, paperWhite=203 nits, uiBrightness=1`）。
- ✅ SKSEMF 直通 ASCII：MCM Bridge 改名框可正常输入英文、`-`、`+`、空格与符号（日志实证：转发 `+`×9、`_`×9、`#`、`@`、`` ` `` 与英文单字；中文提交与候选窗正常）。
- ⬜ 发行版（CI Release 配置 DLL）最终复核：以上两项任选重跑。
- ⬜ 回归：HDR 关闭 / 无社区着色器环境下 8 位背缓冲走原路径（sRGB 直通）无变化。

### 已知问题（未修）

- ⬜ 声明宿主通道（自绘 ImGui 模组界面）上直通 ASCII 会双打：引擎原始事件与提交队列各送一份；中文输入不受影响。

## v3.1.5-beta + SKSEMF 会话死亡收尾 + 原生 ImGui 宿主输入（2026-10-12，CI 构建）

**改动**：present 路径 backbuffer 钉定（`6e7079f`）、SKSEMF 宿主鼠标位置直写 + 会话遥测（`4506718`，io+248 运行时校验）、声明宿主通道路由 + 提交键回显/取消清理（`acda9ea`）、逐界面投递路由（`2f34a38`）、设置窗暂停计数器化（`8332be4`）。
**产物**：GitHub Release `v3.1.5-beta`（CI 构建，内嵌版本 3.1.5-beta；7z 含 GPL LICENSE 与 README）。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0（RelWithDebInfo-clangcl，内嵌版本 3.1.5-beta，POST_BUILD 已同步到 MO2 mod 目录）。
- ✅ SimpleIMETest **50/50**。
- ✅ Node 直测内嵌桥脚本（`test/MeridianBridge.cjs`）全绿。

### 游戏内（部分已通过，待用户确认 ⬜）

- ✅ 候选窗在 SKSE Menu Framework 菜单之上可见（`6e7079f`；用户实测确认"候选栏出来了"）。
- 🧪 SKSEMF 宿主鼠标位置直写：19:23 日志一次数据点——io+248 校验通过、会话中一次点击后字段仍是活动项（activeId 跨点击帧保持）、会话由用户 Esc 结束；用户终验 ⬜。
- ⬜ 声明宿主（自绘 ImGui、不注册菜单的模组）中文投递：中文进入宿主自己的输入框而非 SimpleIME 浮层；候选窗不被其菜单盖住。
- ⬜ 提交键回显补偿：提交后字段无多余字符（"mei" + 空格提交"没" → 字段只有"没"）。
- ⬜ Esc 取消组字：字面里不残留拼音字母（不再留下 "mei"）。
- ⬜ 设置窗暂停语义：打开设置不再让游戏暂停、不逼关宿主界面。
- ⬜ 发行版（CI Release 配置 DLL）最终复核：以上任选若干项重跑一遍。

## v2.3.2 + Meridian/Prisma(2026-10-01 构建,未发布)

**产物**:SimpleIME.dll(md5 `e9fae88e…`),build / dist / MO2 三处一致,内嵌版本 2.3.2。
**环境**:Skyrim AE 1.6.1170(SE 1.5.97 未测),MO2,E:\Skyrim AE。

> **2026-10-01 首次游戏实测结论**(日志 `D:\Documents\My Games\...\SKSE\SimpleIME.log`):
> Meridian 焦点钩子与 IME 启用链路全部正常(10:57:24 view 3 gained focus → 43ms 后 IME enabled),
> 但 **IME 线程活动 TIP 停在"美式键盘"** ——本会话启动期的 WM_NCACTIVATE 禁用在用户首次输入前发生,
> `m_lastActiveProfile` 为空,启用路径静默"保持当前"(英文),导致无组合、无候选框、只有英文字母。
> 日志中 微信输入法↔美式键盘 的反复切换即用户手动 Win+Space 拉锯;10:57:48 的 IME disabled
> 与 10:57:55 的重新启用是 Shift+Tab 触发的 Steam 覆盖层开关(非 Meridian 路径缺陷)。
> 另:该次实测运行的是上一轮 DLL(内嵌 JS 因原始字符串截断而残缺,见第 9 轮)。
> **2026-10-01 第二次实测结论**(新 DLL e9fae88e):TIP 回退生效("activating the user's IME
> '微信输入法'"),IME 启用正常,但仍无候选框。**真正根因:点击把 Win32 焦点从 ImeWnd 抢到游戏
> 窗口**——组合只发生在 ImeWnd,而游戏线程被 DoEnableMod 摘除了 IME 上下文,点击后键永远到不了
> 组合面。控制台不需要点击所以从未暴露;Meridian 是点击驱动 UI 必踩。用户 Win+Space 拉锯即症状。
> **修复**:Meridian 会话期间游戏窗口一获得焦点(WM_IME_SETCONTEXT TRUE)即经
> `SimpleIME.ReclaimImeFocus.v1` 延迟把焦点还回 ImeWnd(鼠标按位置派发,游戏/Meridian 鼠标交互
> 不受影响);`EnableIme(true)` 回退分支增加"已有 TIP 活跃则跳过"去抖。产物 md5 `797f0753…`。

### 离线(已通过 🧪)

- ✅ 插件构建 EXIT 0,内嵌版本 2.3.2, warnings 仅剩既有 `__uuidof`/vendored toml 两类。
- ✅ SimpleIMETest **26/26**(既有 16 项 + 新增 10 项:Meridian ABI/协商 4 项、
  会话协议纯逻辑 6 项;含 meridian/prisma 配置默认值与双向转换断言)。
- ✅ Meridian ABI/协商测试:`View/1` 虚表 slot 9 = TryFocus(MSVC 兼容布局哨兵断言)、
  协商 helper 的接受/拒绝/空指针分支。
- ✅ Meridian 会话协议纯逻辑:listener 载荷分类(ready/inserted/no-field/failed/陈旧会话忽略)、
  JsString 转义(引号/反斜杠/换行/U+2028/U+2029/代理对)。
- ✅ Node 直测内嵌桥脚本:Unicode 提交、注入样例落地为字面文本、过期会话/字段、只读/密码拒绝、
  cancel/blur/iframe、execCommand 失败回报、重复注入幂等(**并借此发现并修复了原始字符串
  终止符吞掉 IIFE 收尾括号、DLL 内 JS 残缺的发布级 bug**)。

### 游戏内(待验证 ⬜)

- ⬜ Meridian 焦点联动:打开 Tailor(或任一 Meridian 界面)→ 日志出现
  "Meridian view … gained focus" 与 "IME enabled";关闭 → "lost focus" + IME 关闭。
- ⬜ Meridian 中文输入:候选上屏文字逐字出现在 Meridian 网页输入框,搜索/命名框 input 事件正常。
- ⬜ Meridian 英文直输:IME 开启状态下英文经 ImeWnd WM_CHAR → 桥提交,无双重字符。
- ⬜ 焦点切换/菜单关闭竞态:组合中直接 Esc 关闭 Meridian 菜单 → 无崩溃、无残留文本队列
  (日志可见 "lost focus … cleaning up")。
- ⬜ 提交回执超时路径:极难人工触发;如有 "commit acknowledgment timed out" 日志出现即为路径生效。
- ⬜ Prisma 避让:装 Outfit Wheeler,Prisma 界面持焦时 IME 无法启用(日志 "IME enable suppressed:
  Prisma UI owns input");Prisma 释放后控制台/文本框输入恢复正常。
- ⬜ Prisma 关联握手:打开/关闭 Prisma 文本框时日志出现 "PrismaUI associated its IME context"。
- ⬜ 回归:SkyUI 控制台/Modex 等 Scaleform 输入、粘贴、语言栏、F2 设置窗口、读档后状态,全部与
  v2.3.2 基线一致。
- ⬜ 互斥:安装其他同样占用 Meridian View/1 注入路径的输入类 mod 时,SimpleIME 日志明确记录
  "Meridian input support stays off" 且无双重上屏(Prisma 避让仍工作)。

### 配置开关

- `[input] meridian_support`(默认 true)/ `[input] prisma_avoidance`(默认 true)。
- 两个开关置 false 均应完全关闭对应功能(日志确认)。

## v3.1.4-beta + 清理重构（2026-10-08，CI 构建）

**改动**：精简重构 L0–L4（`docs/CLEANUP-PLAN.md`，`7ceebcd` 起约 45 提交）：死码删除、Hooks/UI/核心层去重单源化、ImGui 输入态修复独立 TU、BridgeScript 移头 + Node 自测激活、长函数拆分、仓库卫生（PROGRESS 归档 / ADR-0003）。功能侧：disable 不再切语言 profile（`switch_english_layout_on_disable`，默认关，防 ENG 泄漏桌面；`e3449b7`）；`NirnLabBridge::s_state` 竞态修复（`62e826a`）；配置回归网强化（26/26 随机覆盖 + 往返不动点测试）。
**产物**：GitHub Release `v3.1.4-beta`（CI 构建，内嵌版本 3.1.4-beta；7z 含 GPL LICENSE 与 README）。

### 离线（已通过 🧪）

- ✅ 主 DLL 构建 EXIT 0（RelWithDebInfo-clangcl；Release 配置由 CI 构建）。
- ✅ SimpleIMETest **50/50**（新增 settings 往返不动点测试）。
- ✅ Node 直测内嵌桥脚本（`test/MeridianBridge.cjs`）全绿：Unicode、注入样例、陈旧会话/字段、只读/密码、cancel/blur/iframe、overlay ui/pick/hide。
- ✅ 重建 TU 警告与基线逐条吻合、零新增。

### 游戏内（分档验证已通过 ✅，发行版复核待做 ⬜）

- ✅ L0（死码删除）：正常输入无异常（用户确认）。
- ✅ L1 Hooks（四路输入与候选框）：控制台 / Meridian / SKSEMF / Prisma 逐项对照（用户确认）。
- ✅ L1 UI（F2 设置窗四页签、语言栏、候选窗横/竖、悬停高亮）：截图对照（用户确认）。
- ✅ L1 Core（组合中 Esc、Win+Shift+S 切窗、读档、Shift 中英切换）：用户确认。
- ✅ L2（窗口过程拆分 / 候选药丸 painter / 字体构建页结果卡 / `_DEBUG` 覆盖层在）：用户确认。
- ✅ disable 不切语言 profile：游戏内验证 ENG 不再残留任务栏（特性开发轮次）。
- ⬜ 发行版（CI Release 配置 DLL）最终复核：以上任选若干项重跑一遍。

## v3.0.0-beta + NirNLab UIPlatform 后端 + 去痕改名(2026-10-05)

**改动**:Meridian 输入支持新增 NirnLabUIPlatform 主后端(SKSE 消息 2250–2253 协商 →
AddOrGetBrowser/ReleaseBrowserHandle/SetBrowserFocused 公开槽位钩子 → AddFunctionCallback
页面回调通道),View/1 槽 9 钩子降级为老版本回退;BridgeScript 以 SimpleIME 自有实现重写
(协议形状不变,report 走 `SimpleIME.result`/`simpleIMEResult` 双通道)。聚焦期间以自有
AddOrGetBrowser 引用钉住浏览器,防止宿主析构竞态。
**去痕(用户指示)**:协议名改名(`__simpleIME`/`simpleIMEResult`/CSS
`simpleime-*`/字体 `SimpleIME Primary`),注释与 NOTICES/README 技术署名全部移除,
兼容性说明删除(运行时互斥检测保留,不点名);版本 **3.0.0-beta**。
**产物**:GitHub Release 资产 `SimpleIME-3.0.0-beta-Release.7z`(CI 构建,Release 配置);
内嵌 ProductVersion/FileVersion 均为 3.0.0-beta。

**实测虚表布局(重要,两编译器一致)**:MSVC/clang-cl 对**同名重载虚函数按声明逆序**排布 ——
API 2.0+ 的槽位为 [1]=AddOrGetBrowser(6 参 settings 重载)、[2]=AddOrGetBrowser(5 参)、
[3]=ReleaseBrowserHandle;1.x 无重载为声明序 [1]=AddOrGetBrowser、[2]=Release。槽位表按
协商到的 API 主版本选择(`NirnLabApi.h SlotsFor`),绝不可按声明序假设。

### 离线(已通过 🧪)

- ✅ 主 DLL 构建 EXIT 0(SimpleIME.dll 链接成功);SimpleIMETest **48/48**(新增:
  NirnLab ABI 槽位探针 4 项 —— IBrowser 槽 6=SetBrowserFocused、3.3 槽 1/2/3、1.1 槽 1/2;
  版本门控 3 项 —— 支持 1.x–3.x、4.x 拒绝、重载存在性;JSON 串参数解码 3 项)。
- ✅ Node 直测内嵌桥脚本(clean-room 重写版):原 20+ 断言全过(Unicode、注入样例、过期
  会话/字段、只读/密码、cancel/blur/iframe、overlay ui/pick/hide),新增双通道 report 断言
  (SimpleIME.result 优先、simpleIMEResult 回退、双通道并存无重复、无通道不抛异常)。

### 游戏内(待验证 ⬜)

- ⬜ UIPlatform 焦点联动:打开任一 UIPlatform 界面(如 SkipQuestNG)→ 日志依次出现
  "NirnLabUIPlatform x.y detected (API x.y)"、"UIPlatform focus backend installed"、
  "UIPlatform browser … gained focus" 与 IME 启用;关闭 → "lost focus" + IME 关闭。
- ⬜ UIPlatform 中文输入:组合串/候选浮层出现在页面输入框锚点,上屏文字逐字进入 DOM,
  漏字补偿(拼音回删)正常。
- ⬜ UIPlatform 提交回执:SimpleIME.result 通道载荷到达("capture session N ready"),
  静默重注册路径(4 次静默后重挂绑定)不触发即最佳。
- ⬜ 浏览器生命周期:界面关闭(最后引用释放)→ 日志 "lost focus" 或 "last external
  reference was released",无崩溃;同一界面重开输入正常。
- ⬜ 双栈共存:同时装 MeridianUI.dll(View/1 mod)与 NirnLabUIPlatform.dll 时两后端
  会话互不干扰,焦点切换日志正确("focus moved from … to …")。
- ⬜ View/1 回退回归:Tailor(View/1)输入行为与上一版一致。
- ⬜ 版本门控:若用户环境为 NirnLab 1.x,日志报出实际版本且按 1.x 槽位表钩挂("slots 1,2");
  若为 4.x(未来),日志 "API version 4.x is not supported" 且功能优雅关闭、游戏稳定。
- ⬜ 回归:诊断剪贴板新增 "NirnLab UIPlatform" 行且版本正确;SkyUI/SKSEMF/控制台输入与
  既有基线一致。

### 配置开关

- `[input] meridian_support` 同时门控两个 Meridian 后端(UIPlatform + View/1),默认 true。

## 3.4.1-beta 测试包（2026-11-26）

> 3.4.0-beta + "重激活后一次性还原模式"单点修复（见 `changelog-3.4.1-beta.md`）。
> 未提交、未打 tag。

**产物**

- `dist/SimpleIME-3.4.1-beta-Release.7z`（1486261 字节）。
- 包内 `SKSE/Plugins/SimpleIME.dll`：Release，**4,413,952 字节**，
  md5 `39576b48f6baf18d627fa03ceac00a2e`，版本资源 `FileVersion/ProductVersion = 3.4.1-beta`；
  与 `build/release-clangcl-ninja-vcpkg/SimpleIME.dll` 字节与 md5 完全一致。
- 包结构：顶层目录 `SimpleIME-3.4.1-beta-Release/`，内含 LICENSE、README.md、
  SKSE/Plugins/SimpleIME.dll、interface/SimpleIME/（配置 + 六份翻译 + 图标字体）、
  third_party/（三份许可）。

**离线（已通过 🧪）**

- ✅ `SimpleIMETest` **186/186**（新增 `ReactivateRestore` 5 例）。
- ✅ Release 配置构建 + cpack，版本资源 `3.4.1-beta`；脚本 `build/_release_341.cmd`
  （增量构建，不重建 Release 目录）。

**实机判断标准（作废——3.4.1 已撤回，见本节末尾的反证）**

- ❌ 控制台里按 Shift 切到英：目标从未达成；还原路径反而吞掉了真实的 Shift 切换。
- ❌ 日志出现 `The IME reset its conversion mode … re-applying …`：出现 3 次，但每次都在
  用户 keyup 后 30–36 ms —— 触发条件本身不成立。
- ⬜ 连续两次 Shift（间隔 > 1 s）两次都生效；间隔 < 1 s 且第二次被吞属已知取舍，
  日志会出现连续两行 `re-applying`。
- ⬜ 退出控制台再进入：模式仍是上次切到的那个，指示器一致。
- ⬜ 中文组字/候选/上屏不受影响（每次模式变化仍会重激活一次 TIP）。

**实机记录（2026-11-26 19:41–19:47，日志 167 行）**

- ✅ 加载版本 `SimpleIME(3.4.1.0)`。
- ✅ 会话起点纠正生效：
  `The IME set its conversion mode to 0x0 right after the session start; re-applying the
  remembered 0x1`（19:44:02.736）。控制台打开后输入法先写了 0x0，旧有的
  `MaybeReassertRememberedMode` 在 40 ms 内改回 0x1，随后候选窗正常弹出（19:44:20.527）。
  —— 这条**不是**本次新增的还原路径，是本版之前就有的会话起点保险。
- ✅ 一次真实模式切换（`0x1` → `0x401`，19:44:19.676）走完
  `Mirrored` → `Re-activated`，之后**没有**回弹，中文输入正常。
- ✅ 用户复测结论："问题似乎解决了"。退出/重开控制台多次（19:44:23–19:46:57），
  记忆模式 `0x401` 每次正确恢复（`Persisted the last confirmed conversion mode 0x401`）。

**本轮未覆盖（⚠️ 不能据此认为新增还原路径已验）**

- 整份日志**没有任何 `0x0` 发布**（除会话起点那一行），即"按 Shift 切到英"这个
  触发条件本轮一次都没发生。`The IME reset its conversion mode … re-applying …`
  一行也没出现——因为没发生回弹，不是因为它没生效。
- 下轮需要的最小复现：控制台里按 Shift → 指示器应变**英**且**打出来是字母**；
  再按 Shift → 回中。若日志出现 `re-applying`，说明还原路径走了；若指示器仍与
  输入相反，把该轮日志贴回来，判定改看 keydown/keyup 与会话焦点的时间关系。

**3.4.1 结论：修复失败，已撤回（2026-11-26 20:01–20:02 日志，214 行）**

- ❌ 症状复现，且新增"有时候按 Shift 中英不会切换"。
- 反证一：8 次 `Re-activated the active input profile` 之后**没有一次**自发回弹，
  下一次模式变化都在 1.8–3.3 s 且紧跟 `Bare Shift tap … stands down`（= 用户 keyup）。
  "重激活让 TIP 重新初始化"这一前提不成立。
- 反证二：3 次 `re-applying`（20:02:03.585 / 05.584 / 07.042）后 30–36 ms 均有
  `stands down` → 还原改回的每一次都是**真实 Shift 切换**。

## 3.4.2-beta 测试包（2026-11-26）

> 3.4.1 的还原撤回 + 真正的修复（TIP 能力表不得绕过语言门）。未提交、未打 tag。

**产物**

- `dist/SimpleIME-3.4.2-beta-Release.7z`（1486983 字节）。
- 包内 `SKSE/Plugins/SimpleIME.dll`：Release，**4,411,904 字节**，
  md5 `3d9e928a6abc911176517724d83e8c49`，版本资源 `FileVersion/ProductVersion = 3.4.2-beta`；
  与 `build/release-clangcl-ninja-vcpkg/SimpleIME.dll` 字节与 md5 完全一致。
- 顶层目录 `SimpleIME-3.4.2-beta-Release/`；内容同前（LICENSE、README.md、SKSE、interface、third_party）。

**根因（已在代码与日志两侧确认）**

`ApplyCompositionScriptEvidence` 里 `infer = tip.known ? tip.caps.inferFromComposition :
ShouldInferFromComposition(PRIMARYLANGID)`：中文 TIP 一被声明就绕过语言门，而中文组字串
本身就是拼音 ASCII → 每次击键判成半角英文 → 清 NATIVE → 语言条「英 半角」，提交汉字时
再变回「中」。这是 3.4.0（T15）引入的，3.4.1 没有触及。

**离线（已通过 🧪）**

- ✅ `SimpleIMETest` **182/182**（删 5 例还原测试，新增
  `TipProfileInference.a_declared_tip_can_only_narrow_the_language_gate`）。
- ✅ Release 构建 + cpack；脚本 `build/_release_342.cmd`。

**实机验证（2026-11-26 20:09–20:13 日志，201 行）**

- ✅ 加载版本 `SimpleIME(3.4.2.0)`。
- ✅ 组字期不再变英：6 次候选窗（中文组字）之间**没有任何 `0x0` 发布**；整份日志唯一的
  `0x0`（20:13:15.680）紧跟在一次真实的 `armed` 之后。3.4.0/3.4.1 里"每次击键清 NATIVE"
  的形状消失。
- ✅ Shift 每次都切换：2 次 `Bare Shift tap armed (revision 6 / 10)`，各自 120 ms 内出现
  `Context conversion mode changed`（`0x1 → 0x401`、`0x401 → 0x0`），并各有
  `stands down`；`toggling the displayed 中/英`（预测代打）0 次——输入法自己发布，
  预测正确让位。
- ✅ 还原路径已不存在：整份日志只有 1 条 `re-applying`，是会话起点的旧保险
  （`The IME set its conversion mode to … right after the session start`），
  `right after the language-bar re-activation` 0 次。
- ✅ 四次进出控制台：每次 enable 都按记忆值发布（`0x1` / `0x401`），与退出前一致。
- ✅ 用户复测结论："问题解决了"。

**第二轮（2026-11-26 20:18–20:21 日志，120 行）+ 验收范围收窄**

- ✅ 版本 `3.4.2.0`；组字期仍无 `0x0` 污染（字段与控制台两段都验到）。
- ✅ **SKSE Menu Framework 字段（中文）首次实机**：
  `text session begin (lease acquired)` 20:20:26.368 → 两次候选窗
  （`imePos=(273,243)`，`composing=true`）→ `text session end … 23531 ms`，
  `0 mouse press`、`0 return/3 escape`、`fieldActive=false` 收尾干净，无崩溃。
- ✅ 字段内 Shift：`armed (revision 0)` 20:20:39.704 → 120 ms 后 `0x401` → `stands down`。
- ✅ 控制台段（20:20:53–20:21:02）沿用上一轮结论。
- ✅ 范围变更：**日文移出验收范围**（作者侧不使用）；**Tailor 改为自带原生输入支持的框架，
  SimpleIME 侧不再适配**（`SUPPORT-MATRIX.md` 第 4 节同步）。

**仍待验（发版前剩下这些）**

- ✅ 英文直通单字母 / 方向键与回车退格：2026-11-26 用户实测确认（日志侧看不到字符，按实测记录）。
- ⬜ Imm32 后端（`enable_tsf = false`）的模式戳记——仍是唯一未经实机的后端。
- — NirnLab UIPlatform / Prisma UI / InputHost 契约宿主：按 2026-11-26 的范围决定，不计入本次发版。

## 3.4.0-beta 最终包（2026-11-26）

> 内容 = 3.4.2 的代码（3.4.1 的错误修复已撤回），版本资源回到 `3.4.0-beta`。
> 未提交、未打 tag。**不含 T2 的删除**——发出去的二进制必须等于被实测过的那一份。

**产物**

- `dist/SimpleIME-3.4.0-beta-Release.7z`（**1484706 字节**，2026-11-26 20:49 重出；
  中间包 3.4.1/3.4.2/3.4.3 与旧的 superseded 包已删除）。
- 包内 `SKSE/Plugins/SimpleIME.dll`：Release，**4,408,320 字节**，
  md5 `0bcff8179fc4cb75070b05f3fb59c269`，sha256 前缀 `c67df4f7518452f0`，
  版本资源 `FileVersion/ProductVersion = 3.4.0-beta`；与构建产物字节与 md5 一致。
- 顶层目录 `SimpleIME-3.4.0-beta-Release/`：LICENSE、README.md、SKSE、
  interface/SimpleIME、third_party。

本包**已含 T2 清理**（退格补偿与提交回显记账已删除，见下方「T2 清理」一节）。

**实机覆盖（截至本包）**

- ✅ 控制台 × 中文 × TSF（多轮）：组字期语言条不再变「英」，Shift 每次 120 ms 内切换，
  模式记忆跨会话一致。
- ✅ SKSE Menu Framework ImGui 字段 × 中文：23.5 s 会话、两次组字、字段内 Shift、收尾干净。
- ✅ Modex ImGui 字段 × 中文：20:27:41–20:28:10 四次组字，无异常、无 `0x0` 污染。
- ✅ 英文直通与方向键/回车/退格：用户实测确认。
- ⬜ Imm32 后端：唯一未经实机的后端。
## T2 清理（原记作 3.4.3-beta，已并入 3.4.0-beta）

> 3.4.0-beta 之后把 T1 变成死代码的退格补偿与提交回显记账整段删掉。行为不应改变。

**产物**：`dist/SimpleIME-3.4.3-beta-Release.7z`（1486263 字节）；包内 DLL 4,408,320 字节，
md5 `f6c64085aaf9b8832e275f15d609770e`，版本资源 `3.4.3-beta`，与构建产物一致。

**删掉的**：`SendUiString` 的 `eraseLetters`、`PendingCommit::eraseLetters` 与 drain 的退格投递段、
`ImeWnd` 的组字长度退格计算与 `kMaxLeakedLetterErase`、`PendingCommit::seq`/
`awaitingCommitEcho` + `g_lastCommitSeq`/`g_nextCommitSeq` + `NoteCommitKeyEcho`、
`g_imeAwareHost` 与 `SimpleIME.ImeAware` 的读取、`kForcedHostChannels`/`ForcedChannelOf`。

**特意没删**：`SkseMenuFrameworkBridge::NeutralizeRawAscii` 的 ASCII 中和——它是注入侧
`ShouldInjectCodepoint(…, RawAsciiEchoSuppressed())` 的另一半，并覆盖全局中和拿不到的
`TRANSITION_GRACE_MS` 会话建立窗口。T2 清单里这条结论改为"不可删"。

**离线**：`SimpleIMETest` 100/182 全绿；Release + cpack EXIT 0。

**实机待验（应和 3.4.0-beta 完全一致）**：控制台中文组字与上屏、ImGui 字段英文单字母只出现一次、
方向键/回车/退格、模式记忆。
