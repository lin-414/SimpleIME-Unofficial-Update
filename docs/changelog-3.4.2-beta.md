# 3.4.2-beta

> **未单独发布。** 这一版的修复（TIP 能力表不得绕过语言门）已并入 3.4.0-beta 正式包。

> 3.4.1 的修复**撤回**，换成有日志根据的那一个。离线全绿（单测 182/182、Release 构建、cpack）。

## 结论先说

3.4.1 里加的"重激活后一次性还原"是**错的**，本版删除；真正的根因是 3.4.0（T15）引入的
**TIP 能力表绕过了语言门**。

## 3.4.1 为什么错（用 3.4.1 自己的日志反驳自己）

- **假设**：重激活会让 TIP 重新初始化，微软拼音随后把默认模式 0x401（中）写回，
  于是用户的 Shift 被悄悄改回去。
- **反驳一**：3.4.1 日志（20:01:52 – 20:02:26）有 8 次 `Re-activated the active input profile`，
  之后**没有任何一次**自发回弹；下一次模式变化都在 1.8–3.3 s 后，并且紧跟一次
  `Bare Shift tap … stands down`（= 用户 keyup + 40 ms）。**重激活并不会让 TIP 重发模式。**
- **反驳二**：3 次 `The IME reset its conversion mode … re-applying …`（20:02:03.585 /
  05.584 / 07.042）每一次后面 30–36 ms 都有一条 `stands down`——那是用户真实的 Shift
  keyup。也就是说，还原路径吃掉的全是**真实切换**，正是"有时候按 Shift 中英状态不会切换"
  的来源。
- 附带伤害：还原回写的值也会 bump `ConversionModeRevision`，让裸 Shift 预测误判为
  "输入法自己发布过了"而让位。

## 真正的根因

`TextStore::ApplyCompositionScriptEvidence` 的判定是：

```cpp
const bool infer = tip.known ? tip.caps.inferFromComposition
                             : CompositionScript::ShouldInferFromComposition(PRIMARYLANGID(...));
```

`CompositionScriptLogic.h` 的规则是"只有日文可以按组字内容推断"——中文组字串本身就是
拼音 ASCII，ASCII 在中文里**不能**证明是英文。但 T15 的能力表一旦命中（微软拼音在内置表里，
`inferFromComposition = true`），就**整个绕过**了语言门。于是：

1. 组字开始 → 预编辑串是 `nihao`（半角 ASCII）→ `EvidenceFor(HalfWidthAscii)` 判定
   "英语" → 清掉 NATIVE → State 变成 `0x400` → 语言条显示 **英 半角**；
2. 输入法实际仍在中文，候选窗照常弹，打字照常上中文；
3. 提交时正文是汉字 → 又判成 NATIVE → 语言条变回 **中**。

这就是"开启控制台显示中，打字时变英，实际是中文，退出时变回中"的完整闭环。

## 本版改动

- `include/ime/TipProfileLogic.h`：新增 `ShouldInferFromComposition(languageAllows, known, caps)`。
  **能力只能收窄语言门，不能放宽**；内置表把微软拼音的 `inferFromComposition` 改为 `false`
  （它自己发布转换模式，本来就不该被推断覆盖）。
- `src/tsf/TextStore.cpp`：两门同时成立才推断。
- 删除 `include/utils/ReactivateRestoreLogic.h`、对应单测与 `TextStore.h` 里的三个成员，
  `TextService` 的两处接线一并移除（模式镜像与重激活本身保留）。
- `src/ImeWnd.cpp`：裸 Shift keydown 增加一行
  `Bare Shift tap armed (conversion-mode revision N)`，下一轮日志据此判断
  "输入法真的没发布" 还是 "预测被错误的 revision 掐掉"。

## 离线验证

- `SimpleIMETest` **182/182**（删 5 例还原测试，新增 1 例语言门收窄测试）。
- Release 配置构建 + cpack，版本资源 3.4.2-beta。

## 实机要看的

见 `docs/VALIDATION.md` 的「3.4.2-beta」一节：组字期语言条应保持 **中**；Shift 每次都应切换。
