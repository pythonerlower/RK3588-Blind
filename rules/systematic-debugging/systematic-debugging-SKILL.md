---
name: systematic-debugging
description: >
  用于 Bug、Crash、错误输出、测试失败、性能回退、环境异常和集成故障。
  强制执行基于证据的系统化调试：复现、定位第一个错误状态、建立单一假设、
  进行最小实验、验证根因、实施最小修复并建立回归保护。
---

# Systematic Debugging

## 1. Iron Law

**NO FIX WITHOUT ROOT-CAUSE INVESTIGATION.**

在没有形成可解释当前证据的根因假设之前：

不得直接修改生产行为。

---

## 2. Debugging State Machine

```text
OBSERVE
   ↓
REPRODUCE
   ↓
LOCALIZE
   ↓
FORM ONE HYPOTHESIS
   ↓
MINIMAL EXPERIMENT
   ↓
EVALUATE
   ├── HYPOTHESIS REJECTED → NEW HYPOTHESIS
   └── HYPOTHESIS SUPPORTED
               ↓
          FIX ROOT CAUSE
               ↓
        REGRESSION PROTECTION
               ↓
             VERIFY
```

---

## 3. Step 1 — Read the Evidence

完整检查可用证据：

- error；
- warning；
- stack trace；
- exit code；
- logs；
- failing assertion；
- failing input；
- recent diff；
- environment difference；
- timing / resource behavior。

不要只看：

- 最后一行错误；
- 最显眼的异常；
- 最容易修改的位置。

目标是建立：

> 已知事实是什么？

---

## 4. Step 2 — Reproduce

回答：

1. 如何稳定触发？
2. 是否每次都发生？
3. 最小触发条件是什么？
4. 哪些条件不会触发？
5. 修改前是否已经存在？

如果无法复现：

优先增加：

- 日志；
- 断言；
- tracing；
- 输入记录；
- 状态打印；
- 最小复现脚本。

不要用猜测替代复现。

---

## 5. Step 3 — Localize the First Bad State

沿数据流追踪：

```text
INPUT
→ PARSE / TRANSFORM
→ STATE
→ CALL
→ OUTPUT
```

寻找：

**第一个从正确变成错误的位置。**

不要只修复最终崩溃点。

例如：

- 最终空指针可能来自更早的数据解析失败；
- API 500 可能来自数据库状态错误；
- UI 错误可能来自接口数据契约变化。

优先修复：

> 第一个错误状态产生的地方。

---

## 6. Step 4 — Form One Hypothesis

一次只建立一个主要假设。

写成：

> 我认为 X 是根因，因为证据 Y；如果 X 正确，那么实验 Z 应产生结果 R。

好的假设：

- 可证伪；
- 与现有证据一致；
- 能指导最小实验。

差的假设：

- “可能是并发问题”；
- “也许缓存有问题”；
- “试试升级一下依赖”。

---

## 7. Step 5 — Minimal Experiment

实验的目标是：

**验证假设，而不是顺便修复所有问题。**

一次只改变一个主要变量。

允许的实验：

- 增加一条观测日志；
- 用固定输入绕过一个阶段；
- 独立调用某个函数；
- 暂时禁用一个组件；
- 构造最小测试；
- 对比正常 / 异常环境。

禁止：

- 同时改三个可能原因；
- 大范围重构后观察“似乎好了”；
- 升级多个依赖后猜哪个有效。

---

## 8. Step 6 — Evaluate

实验后明确判断：

### Supported

证据支持当前假设。

继续进行最小根因修复。

### Rejected

证据否定当前假设。

撤销无意义的实验性修改，建立新假设。

### Inconclusive

证据不足。

增加观测，不要直接跳到修复。

---

## 9. One Hypothesis, One Experiment

严格遵守：

```text
Hypothesis A
→ Experiment A
→ Result
→ Conclusion
```

然后才能进入：

```text
Hypothesis B
```

这是防止 Patch Roulette 的核心规则。

---

## 10. Three-Failure Rule

如果已经进行了 3 次**独立、合理、基于日志或其他证据的修复尝试**仍未解决：

立即停止继续修改生产代码和堆叠 Patch。

每次尝试必须能够回答：

- 使用了哪些已有 log、trace、失败输入或状态证据；
- 当前根因假设是什么；
- 做了哪一个最小修改或实验；
- 预期信号是什么；
- 实际结果支持、否定还是无法判断该假设。

三次失败后必须进入 Debug Reset：

1. 保存并整理现有日志，不继续扩大修改范围；
2. 撤销或隔离没有证据价值的实验性修改；
3. 建立最小复现程序、失败测试或可重复复现脚本；
4. 如果当前层级无法复现，沿调用链向输入、依赖或更底层边界重新定位；
5. 重新建立问题模型和单一根因假设；
6. 在调试记录中列出三次尝试、各自证据、结果和已经排除的方向。

完成 Debug Reset 前，不得开始第四次修复尝试。

重新检查：

- 需求理解是否错误；
- 数据模型是否错误；
- 生命周期假设是否错误；
- 接口边界是否错误；
- 并发模型是否错误；
- 第三方行为是否被误解；
- 环境假设是否错误；
- 当前架构是否使局部修复无效。

此时优先：

**重新建立问题模型。**

而不是执行第四个随机修复。

---

## 11. Fix the Root Cause

确认根因后：

1. 使用能够消除根因的最小修改；
2. 不扩大无关范围；
3. 保留现有契约，除非根因本身要求改变契约；
4. 删除仅用于实验的临时代码；
5. 保持错误路径可观察。

---

## 12. Regression Protection

Bug 修复后尽可能留下防复发机制。

优先级：

1. 自动回归测试；
2. integration test；
3. smoke test；
4. validation script；
5. assertion；
6. runtime guard；
7. 明确人工复现步骤。

目标不是：

> 这次不报错。

而是：

> 同类错误以后能够被更早发现。

---

## 13. Pre-Existing Failures

如果修改前已有失败：

标记：

**PRE-EXISTING FAILURE**

需要区分：

- 已存在故障；
- 当前修改导致的新故障；
- 当前修改修复的故障。

不得把基线问题误判为当前回归。

---

## 14. Debug Record

复杂调试应记录：

```markdown
## Problem

## Reproduction

## Evidence

## Hypothesis

## Experiment

## Result

## Root Cause

## Fix

## Regression Protection

## Remaining Risks
```

记录重点是：

**结论和排除过程。**

不是把所有终端输出复制进去。

---

## 15. Prohibited Patterns

### Patch Roulette

连续修改多个位置直到错误消失。

### Multi-Variable Debugging

一次改变多个关键变量。

### Symptom Patching

只消除最终报错，不追踪错误状态来源。

### Silent Recovery

吞掉错误让程序继续运行。

### Confidence-Based Fix

因为代码“看起来合理”就认定问题已解决。

### Rewrite as Debugging

在根因未知时大规模重写相关模块。

---

## 16. Exit Criteria

只有满足以下条件才离开 Debugging 阶段：

- 已有可解释证据的根因；
- 修复直接针对根因；
- 原始问题无法再按复现方式触发；
- 已运行适当回归验证；
- 临时实验修改已清理；
- 未验证部分已明确标记。

然后进入：

`review` → `verification`
