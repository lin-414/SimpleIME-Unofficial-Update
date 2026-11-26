# 3.4.1-beta

> **未发布，内容已撤回。** 这一版的"重激活后一次性还原"被其实机日志证伪（它改回的全是
> 真实 Shift 切换），3.4.2 已整段删除，最终随 3.4.0-beta 发布。

> 3.4.0-beta 之上的单点修复。离线全绿（单测 186/186、Release 构建、cpack），
> 但**修复本身仍需实机确认**——它改的正是只在游戏里才出现的时序。

## 症状

控制台里输入中文时，语言状态指示（任务栏的中/英 芯片，以及 SimpleIME 自己的语言条）
显示 **英**，而实际打出的是中文；退出控制台后指示又变回 **中**。

## 日志证据（2026-11-26 19:29:51 – 19:30:02）

一次会话里出现五轮完全相同的形状：

1. `Context conversion mode changed: 0x0` + `Global conversion mode changed: 0x0`
   —— 输入法真的把模式切到了英（0x0）；
2. `Mirrored conversion mode 0x0` + `Re-activated the active input profile`
   —— 我们为了让任务栏芯片重绘，重新激活了当前输入法 profile；
3. 580–660 ms 后 `Context conversion mode changed: 0x401` —— 微软拼音在重激活后
   **把自己的默认模式写回**（0x401 = 中）；
4. `Bare Shift tap: the IME published its own 中/英 toggle; the prediction stands down`
   —— 预测正确地让位。

第 4 轮（19:30:00.161）的目标值本来就是 0x401，所以那次重激活没有产生回弹——
这正好反证了第 3 步的因果：**回弹只在目标值不是输入法默认值时才发生**。

净效果：指示器按用户切到的「英」绘制过一次，之后输入法被我们拉回「中」，
于是「显示英、产出中文」。

## 修复

`Re-activate` 保留（任务栏芯片仍需要它即时重绘），但重激活之后挂一次**一次性还原**：

- 新增 `include/utils/ReactivateRestoreLogic.h`（纯逻辑，无 Windows 依赖）：
  `Decide(pending, now, deadline, observed, target)` → `None / Clear / Reapply`。
- `TextService::DoReactivateProfileKeepingMode` 在写完模式后记录
  `m_reactivateRestoreMode` 与 1 s 的窗口；
- `TextService::UpdateConversionMode(observed)` 在窗口内看到与目标不同的写入，
  判定为 TIP 重新初始化，回写我们的值并**丢弃这次观测**（不走镜像），并把
  `State` 一并纠正；每次激活只纠正一次，第二次仍然不同的写入照常被接受，
  不会变成拉锯。

窗口取 1 s：实测回弹 580–660 ms，而用户自己再按一次 Shift 需要先看到画面反应，
通常在 1 s 以上。

## 已知取舍

- 窗口是时间启发式，不是因果判定：用户在 1 s 内第二次 Shift 会被吞掉一次。
  日志会打印 `The IME reset its conversion mode … re-applying …`，出现即说明
  该轮走了纠正路径。
- 重激活本身仍在（每次模式变化重启一次 TIP），只是不再能偷走用户的模式。
  若将来找到不退格间就能让芯片重绘的办法，它应该整段删除。

## 离线验证

- `SimpleIMETest` **186/186**（新增 `ReactivateRestore` 5 例：无待处理 /
  自家回声 / 窗口内回弹 / 窗口边界 / 只纠正一次）。
- Release 配置构建 + cpack（版本资源 3.4.1-beta）。

## 实机待验

见 `docs/VALIDATION.md` 的「3.4.1-beta 测试包」一节。
