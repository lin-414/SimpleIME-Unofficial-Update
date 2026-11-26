# 支持矩阵

一页看清：支持什么、要什么版本、失败时发生什么、哪些组合已经在真实游戏里验过。

数据来源是代码常量与 [VALIDATION.md](VALIDATION.md) 的实机记录；两者冲突时以代码为准，并应当修文档。

---

## 1. UI 框架

| 框架 | 协商接口 | 最低/支持版本 | 配置键（默认） | 失败时的降级 |
| --- | --- | --- | --- | --- |
| **InputHost 契约 v1** | 导出函数 `SimpleIME_GetInputHostApi` + 宿主注册 | 契约 v1 | 无（宿主自报） | 宿主不装/版本不符 → `Load` 返回 NULL，一切照旧 |
| **NirnLab UIPlatform**（CEF） | `IUIPlatformAPI` vtable + SKSE messaging 2250–2253 | API major 1–3 | `input.ui_platform_support` (true) | 版本超范围 `too old`；null API / vtable 修补失败 / 无应答 `negotiation failed` |
| **SKSE Menu Framework**（ImGui） | 导出 `GetMenuFrameworkVersion`、`igGetIO`、`ImGuiIO_AddInputCharacter` 等 | ≥ 3.7 | `input.skse_menu_framework_support` (true) | 低于 3.7 `too old`；`TMS_SIMEtoSKSEMF.dll` 在场 `conflict`（让位） |
| **Prisma UI**（Ultralight） | `RequestPluginAPI` → `IVPrismaUI1`（只读 `HasAnyActiveFocus`） | 支持 V1 的 PrismaUI | `input.prisma_avoidance` (true) | 缺导出 `negotiation failed`；导出在但返回 null `too old`；两种都转为"握手模式"：只在 Prisma 通告会话时让位，其余时间 IME 照常 |
| **原生 ImGui（无框架）** | 无（探测：连续两次取不到 Scaleform 插入符） | — | `input.imgui_surface_input` (true) | 探测不到就不当作 ImGui 表面；通道靠 `hosts.txt` 或内置表 |
| **原生 Scaleform 字段** | `ControlMap::AllowTextInput` + GFx `kCharEvent` | 游戏本体 | 无 | 始终可用 |

补充：

- `input.suppress_input_while_typing`（true）：组字期间屏蔽游戏输入流（键盘/鼠标/手柄），防止 PgUp 之类触发别的 Mod 快捷键。
- `input.fix_inconsistent_text_entry_count`（true）：治愈未配对的文本输入计数。声明 `SIMPLEIME_HOST_CAP_OWNS_TEXT_ENTRY` 的契约宿主，或在 `hosts.txt` 里写 `owns_text_entry = true` 的模组，会让治愈器让路。
- `core.enable_tsf`（true）：false 时退回 Imm32（能力更少，见第 4 节）。

---

## 2. 状态 token 与设置页

`SupportState` 六态，设置页与诊断串用同一组英文 token：

| 状态 | token | 含义 |
| --- | --- | --- |
| `Active` | `active` | 已协商并可用 |
| `Off` | `off` | 配置关闭（部分桥的开关只在下次启动生效） |
| `Standoff` | `conflict` | 检测到同类桥，主动让位 |
| `NotDetected` | `not detected` | 宿主 DLL 未加载 |
| `TooOld` | `too old` | 宿主在，但版本低于所需接口 |
| `NegotiationFailed` | `negotiation failed` | 宿主够新，但握手失败 |

---

## 3. 声明表（可选文件，放在 `Data/interface/SimpleIME/`，与 SimpleIME.toml 同目录）

| 文件 | 作用 | 优先级 |
| --- | --- | --- |
| `SimpleIME.toml` | 主配置（出厂值见 `contrib/config/SimpleIME.toml`） | — |
| `hosts.txt` | 模组声明：`module \| channel \| owns_text_entry` | 高于契约声明、高于内置表 |
| `tip_profiles.txt` | 输入法声明：`clsid \| infer_from_composition \| fullshape_on_kana \| composition_less_insert \| 名称` | 高于内置表 |

两个文件都**默认不随包分发**（避免覆盖玩家改过的版本），示例在 `contrib/config/`。

内置的模组声明（源码里的兼容兜底）：`fuck.dll`、`quickslot.dll`、`tailor.dll`（仅通道指派）。

内置的输入法声明：微软拼音（CLSID 取自配置示例，能力与默认等价）。

---

## 4. 实机覆盖

图例：✅ 已在真实游戏环境验证；🧪 仅离线（单测/构建）；⬜ 未验证。逐项证据见 [VALIDATION.md](VALIDATION.md)。

### 输入法 × 后端

| 输入法 | TSF | Imm32 |
| --- | --- | --- |
| 微软拼音 | ✅ 多轮（中/英切换、Caps 兼容、模式记忆） | ⬜ |
| 微信输入法 | ✅（不读不写 TSF 隔间，模式靠记忆推断） | ⬜ |
| Google 日本語入力 | ✅（历史；**自 2026-11-26 起不计入验收**） | — |
| Microsoft IME（日文） | ✅（历史；**自 2026-11-26 起不计入验收**） | — |
| 韩文输入法 | ⬜ | ⬜ |
| 其他（俄/德等界面语言已翻译） | ⬜ | ⬜ |

> **Imm32 后端（`enable_tsf = false`）自 2026-11-26 起移出验收范围**：作者侧只用 TSF 模式，
> 该路径保留、离线编译通过，但不作为发版门槛。
>
> 日文自 2026-11-26 起移出验收范围（作者侧不使用日文输入法）。代码路径、
> `CompositionScriptLogic` 的日文推断与既有实机结论都保留，只是不再作为发版前的必验项；
> 下方"宿主 × 输入法"里"日文"一列按同一规则处理。

### 宿主 × 输入法（中文/日文）

| 宿主 | 中文 | 日文 |
| --- | --- | --- |
| 控制台 / Scaleform 字段 | ✅ | ✅ |
| SKSE Menu Framework 字段 | ✅（MCM Bridge 改名框；2026-11-26 ImGui 字段会话 23.5 s + 两次组字） | 范围外 |
| ~~Tailor（EngineEvents 通道）~~ | — Tailor 已改用自带原生输入支持的框架（2026-11-26），SimpleIME 侧不再适配 | — |
| NirnLab UIPlatform（CEF） | ⬜（需装 NirnLabUIPlatform.dll） | 范围外 |
| Prisma UI（Ultralight） | ⬜ | 范围外 |
| InputHost 契约宿主 | 🧪（mock 链路） | 范围外 |

### 本轮改动（T1 / T13 / T15）待验

| 项 | 状态 |
| --- | --- |
| 英文直通单字母（T1 回声中和） | ⬜（需在 ImGui 字段里打一次 `abc`） |
| 组字期拼音不进宿主字面（T1，替代退格补偿） | ✅（2026-11-26 SKSEMF 字段实测，用户确认） |
| ImGui 字段里方向键/回车/退格仍到达宿主（T1） | ⬜ |
| TIP 能力表不得绕过语言门（3.4.2） | ✅（2026-11-26 实机：组字期语言条不再变英） |
| UIPlatform 多页候选可翻页（T13） | ⬜（UIPlatform 未装） |

---

## 5. 已知限制

- **微信输入法**不读也不写任何 TSF 隔间：会话起点的模式只能是"上次记住的值"，在游戏外改过模式仍会不一致（架构固有）。
- **任务栏中/英小标**滞后一拍：小标在触发刷新的按键入队时读取状态，早于输入法切换与回写（架构固有）。以 SimpleIME 自己的语言栏与打字行为为准。
- **Imm32 后端**（`enable_tsf = false`）的模式戳记仅有离线编译通过，没有实机覆盖；
  2026-11-26 起移出验收范围（作者侧只用 TSF），保留代码但不作为发版门槛。
- **Prisma 无 V1 接口**时只能靠握手让位：Prisma 不通告的会话无法检测（更新 PrismaUI 可恢复完整支持）。
- 同进程里只要有另一个 Mod 抢占键盘焦点或钩同一窗口的 `WM_CHAR`，就视为不兼容，SimpleIME 不做规避。
