# 从模组侧接入 SimpleIME

面向"自己画文本框"的模组作者。三件事：选一条接入路径，知道回声不需要自己处理，知道出问题时看哪几行日志。

如果只是想确认当前支持哪些框架、最低版本、失败时会发生什么，看 [SUPPORT-MATRIX.md](SUPPORT-MATRIX.md)。

---

## 三条路径，先选一条

| 你的界面 | 走哪条 | 需要改什么 |
| --- | --- | --- |
| 原生 `IMenu` + Scaleform 输入框（SkyUI 系、自定义 SWF） | **路径 B** | 输入框获得/失去焦点时调 `AllowTextInput`，并转发 GFx 字符事件 |
| 自己的 Dear ImGui（自带上下文，画在 HUD/swapchain 上） | **路径 C** | 同上，外加把"我这界面从哪读字符"告诉 SimpleIME（探测或 `hosts.txt`） |
| CEF / Ultralight / 任何自绘文本控件 | **路径 A（推荐）** | 接入 60 行的 `InputHost` 契约，不依赖任何框架 |

路径 A 不需要你了解 Scaleform、引擎输入队列或回声补偿；它是为"新界面"设计的。路径 B/C 是历史通道，仍然有效。

---

## 路径 A：InputHost 契约（推荐）

完整步骤、能力位说明与参考实现：

- [../include/sdk/SimpleIMEContract.h](../include/sdk/SimpleIMEContract.h)（纯 C，可直接拷进你的项目）
- [../sdk/README.md](../sdk/README.md)（四步接入、能力表、版本策略）
- [../examples/imgui-host/HostExample.cpp](../examples/imgui-host/HostExample.cpp)（约 70 行的完整示例）

要点：

1. `SimpleIMEHost_Load()` 一次，SimpleIME 未安装时返回 NULL，后续全部可跳过；
2. `attach` 拿到 token，keep 住；
3. 每帧 `tick(token, focused, caretX, caretY)`，失去焦点时也要 tick 一次 `focused=0`；
4. 在 `commit` 回调里把 UTF-16 文本插进你自己的字段；
5. 卸载前 `detach`。

`attach` 之后 SimpleIME 会**自己激活 IME**（不需要你调 `AllowTextInput`），500 ms 没有 tick 就当作界面已关闭。

如果你的界面自己持有引擎的文本输入计数（`ControlMap::AllowTextInput`），并且调用不配对，声明 `SIMPLEIME_HOST_CAP_OWNS_TEXT_ENTRY`，否则泄漏治愈器会把这个计数当作残留清零，字段不再能输入。

---

## 路径 B：原生 Scaleform 输入框

两件事：

1. **焦点**：输入框获得/失去焦点时调 `ControlMap::AllowTextInput(true/false)`（引擎函数，不是 SimpleIME 的）。SimpleIME 的 detour 据此开关 IME。
2. **字符**：在你菜单的 `ProcessMessage` 里处理 `RE::UI_MESSAGE_TYPE::kScaleformEvent` + `GFxEvent::EventType::kCharEvent`，用 `charEvent->wcharCode` 写进输入框。

SkyUI 的输入框已经这么做，所以 SkyUI 系模组无需额外工作。

---

## 路径 C：自绘 Dear ImGui

引擎不知道你的 ImGui 上下文，SimpleIME 也无法直接写进去。两条互不相通的收字通道：

- **EngineEvents**：你从引擎输入分发里读 `RE::CharEvent`（Tailor 3.x 的做法）；
- **Scaleform**：你注册了 `IMenu`，把收到的 GFx 字符事件转进自己的 ImGui（Modex 的做法）。

SimpleIME 在识别出"这个文本目标没有 Scaleform 字段"之后，会问你的菜单收不收 GFx 字符事件，据此选通道。两种探测不到的形态（吞下事件却不读载荷）需要在 [../contrib/config/hosts.txt](../contrib/config/hosts.txt) 里声明一行：

~~~
yourmod.dll | engine |
~~~

通道选错的典型表现：提交的中文落进了游戏自己的菜单，你的字段什么都没收到。

---

## 回声：从 v3.3.1 起不需要你处理

引擎在 IME 之前从物理键盘生成 `RE::CharEvent`，所以同一个按键在引擎队列里总会多出一份。以前的宿主各自补偿（跳过转发、按组字长度退格、维护模块名单），并因此产生过三类真实事故：Tailor 里每个字母打两遍、自绘宿主里英文双打、取消组字后字段残留拼音。

现在 SimpleIME 在输入分发钩子里把这些回声统一中和，只有它提交的字符会到达任何 sink（见 `include/utils/CharEchoLogic.h`）。因此：

- **不要在插入前删字符**，也不要为自己做退格补偿；
- 你收到的提交是**一次、且只有一次**；
- 如果字段里仍出现拼音，说明你的界面没有被识别成本文目标（路径 C 的通道问题），而不是回声没处理。

---

## 候选窗位置

- 原生 Scaleform 字段：SimpleIME 从 `GFxMovieView` 取插入符，无需你做任何事。
- 契约宿主：`tick` 里上报 `caretX/caretY`（屏幕像素）并声明 `SIMPLEIME_HOST_CAP_PROVIDES_CARET`，候选窗会锚到你的插入点。
- 自绘 ImGui：在字段获得焦点那一刻把位置告诉 SimpleIME（SKSEMF 桥就是这么做的）；否则它会跟随引擎光标，用户也可以在设置页改成"跟随鼠标/不跟随"。

---

## 冲突与互斥

| 情况 | SimpleIME 的行为 |
| --- | --- |
| `TMS_SIMEtoSKSEMF.dll` 在场 | 内置的 SKSE Menu Framework 支持**主动让位**（状态 `conflict`），避免双重投递 |
| 其他抢占键盘焦点 / 钩同一窗口 `WM_CHAR` 的 Mod | 视为不兼容；SimpleIME 不做规避 |
| `dMenu` | 不支持（它自带渲染与消息管线） |
| `sse-gui` | 可能冲突，把 SimpleIME 排在它之后加载 |

详细的框架支持与降级行为见 [SUPPORT-MATRIX.md](SUPPORT-MATRIX.md)。

---

## 出问题时看哪几行日志

日志在 `Documents/My Games/Skyrim Special Edition/SKSE/SimpleIME.log`（或 MO2 的 `overwrite` 下）。关键词按问题类型：

| 症状 | grep 这些 |
| --- | --- |
| 界面完全收不到字 | `Text target has no Scaleform field`、`InputHost attached`、`attach refused` |
| 中文落到了游戏菜单 | `claimed by declared ImGui host`、`unlisted module` |
| 输入法不激活 | `Session:`（诊断串）、`InputHost .* focused`、`Prisma view focus` |
| 字段里多出字母/拼音 | `Neutralized .* engine character echo`、`Let .* injected commit` |
| 界面自己关了 | `render loop went silent`、`Session ended` |
| 设置页显示不可用 | `too old`、`negotiation failed`、`not detected` |

游戏内"高级 → 复制诊断信息"会一次性复制：版本、SKSE、DPI、IME 后端、三个桥的状态、契约宿主、回声计数、当前 TIP 的 CLSID、当前会话（owner + 心跳）。报障时优先贴这段。

---

## 版本策略

- 契约：`apiVersion` 高于本版拒绝、低于接受；结构体只追加字段，必需长度按前缀计算。
- 框架桥：各自有最低版本门槛（SKSEMF ≥ 3.7、Prisma 需要 `RequestPluginAPI` 的 V1、UIPlatform API major 1..3），版本不对时**降级而不是崩溃**。
- 界面声明（`hosts.txt`、`tip_profiles.txt`）是可选文件，缺失时行为与内置表一致。
