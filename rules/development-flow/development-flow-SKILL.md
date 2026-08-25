---
name: development-flow
description: >
  用于非简单的软件开发、修改、重构、集成和交付任务。
  本 Skill 负责开发流程编排：理解需求、定义结果、检查现状、
  制定计划、建立基线、增量实现，并将调试、测试、审查、
  完成验证和运行交付委派给对应专项 Skill。
---

# Development Flow

## 1. Scope

本 Skill 是**流程编排器**，不是所有工程规则的集合。

它负责回答：

- 当前是什么类型的开发任务？
- 应按什么顺序推进？
- 何时需要切换到 debugging / testing / review / verification / delivery？
- 当前阶段完成后，下一个门是什么？

它**不重复定义**：

- 系统化调试细节；
- 测试方法；
- 代码审查清单；
- 完成验证细节；
- 运行交付清单。

这些由专项 Skill 负责。

---

## 2. Task Classification

开始工作时，识别主要任务模式。

### MODE A — EXPLORE

用于：

- 技术探索；
- Spike；
- Demo；
- Proof of Concept；
- API / 算法可行性验证。

允许降低工程完整度，但必须明确：

> 当前结果属于探索性实现，不自动等同于生产交付。

---

### MODE B — FEATURE

用于新增：

- 功能；
- API；
- 页面；
- CLI；
- 数据处理能力；
- 模块；
- 算法能力。

优先定义：

- 输入；
- 输出；
- 期望行为；
- 边界条件；
- 验收标准。

---

### MODE C — BUGFIX

用于：

- Bug；
- Crash；
- 错误输出；
- 测试失败；
- 性能回退；
- 集成故障；
- 环境问题。

必须切换到 `systematic-debugging`。

---

### MODE D — REFACTOR

目标是：

> 保持外部行为不变，同时改善内部结构。

必须先建立行为基线，然后修改，再进行回归验证。

---

### MODE E — DELIVERY

用于：

- 打包；
- 发布；
- 部署；
- Docker；
- CI/CD；
- Release；
- 面向用户的可运行交付。

必须使用 `delivery` 进行运行门检查。

---

## 3. Standard State Machine

```text
REQUEST
   ↓
UNDERSTAND
   ↓
DEFINE OUTCOME
   ↓
INSPECT EXISTING SYSTEM
   ↓
PLAN
   ↓
ESTABLISH BASELINE
   ↓
IMPLEMENT SMALL CHANGE
   ↓
TEST / DEBUG
   ↓
REVIEW
   ↓
VERIFY
   ↓
DELIVER (when required)
   ↓
DONE
```

---

## 4. Phase 1 — Understand

开始修改前回答：

1. 用户真正想得到什么结果？
2. 当前系统表现是什么？
3. 期望系统表现是什么？
4. 哪些内容明确不属于本次任务？
5. 什么证据可以证明任务完成？

对于已有仓库，必要时调用 `project-context` 恢复上下文。

---

## 5. Phase 2 — Define Outcome

为非简单任务建立最小任务契约。

### Goal

本次必须实现的结果。

### Current Behavior

当前系统实际发生什么。

### Expected Behavior

修改后应该发生什么。

### Non-Goals

明确本次不处理的内容，避免范围膨胀。

### Acceptance Criteria

必须可检查、可执行或可观察。

优先使用：

- 给定输入 A，输出 B；
- 非法输入产生明确错误；
- 原有接口保持兼容；
- 指定命令退出码为 0；
- 服务能够启动；
- 指定核心路径运行成功；
- 某个回归测试通过。

避免模糊标准：

- “代码更好”；
- “应该稳定”；
- “性能不错”；
- “基本完成”。

---

## 6. Phase 3 — Inspect Existing System

设计前先检查现有实现。

至少确认：

- 功能入口在哪里；
- 数据如何流动；
- 哪个模块真正拥有该职责；
- 是否已有类似实现；
- 是否已有测试；
- 是否已有项目级抽象可以复用；
- 哪些调用方可能受影响。

原则：

**优先遵循仓库现有模式，不轻易引入第二套实现体系。**

---

## 7. Phase 4 — Plan

非简单修改必须形成小型执行计划。

每一步至少包含：

### Step
做什么。

### Location
修改哪些文件 / 模块。

### Reason
为什么需要改。

### Verification
完成后运行什么来证明这一小步成立。

优先将工作拆成：

> 小修改 → 验证 → 下一步

避免：

> 先把全部代码写完 → 最后统一测试。

---

## 8. Phase 5 — Establish Baseline

修改前尽可能运行适用的现状检查：

- existing tests；
- build；
- type check；
- lint；
- smoke test；
- example program；
- benchmark；
- integration test。

如果基线原本就失败：

明确记录：

**PRE-EXISTING FAILURE**

不得把已有失败归因于当前修改。

---

## 9. Phase 6 — Implement Incrementally

实现时遵守：

1. 一次完成一个逻辑单位；
2. 保持修改范围与 Goal 对齐；
3. 优先最小、清晰、现有架构兼容的实现；
4. 每个关键步骤之后运行对应验证；
5. 若验证失败且原因未知，切换到 `systematic-debugging`；
6. 不在未验证状态下继续叠加大量新代码。

---

## 10. Delegation Rules

### Missing / stale repository context

使用：

`project-context`

---

### Bug / crash / unexpected behavior

使用：

`systematic-debugging`

---

### Need to prove functional behavior

使用：

`testing`

---

### Implementation appears complete

先使用：

`review`

再使用：

`verification`

---

### User requested runnable / deployable result

在 verification 后使用：

`delivery`

---

## 11. Flow by Task Type

### Simple Change

```text
UNDERSTAND
→ CHANGE
→ VERIFY
```

---

### Feature

```text
DEFINE OUTCOME
→ INSPECT
→ PLAN
→ IMPLEMENT
→ TEST
→ REVIEW
→ VERIFY
```

---

### Bugfix

```text
REPRODUCE
→ SYSTEMATIC DEBUG
→ FIX
→ REGRESSION TEST
→ REVIEW
→ VERIFY
```

---

### Refactor

```text
BASELINE
→ REFACTOR
→ REGRESSION TEST
→ REVIEW
→ VERIFY
```

---

### Delivery

```text
IMPLEMENT
→ TEST
→ REVIEW
→ VERIFY
→ BUILD / START / SMOKE TEST
→ DELIVER
```

---

## 12. Scope Control

实现过程中持续检查：

> 当前变化是否直接服务于 Goal 或 Acceptance Criteria？

如果不是，优先：

- 删除；
- 延后；
- 记录为独立后续任务。

禁止因“附近代码不够漂亮”而自动扩大任务范围。

---

## 13. Completion Transition

`development-flow` 本身无权直接宣布完成。

最终必须经过：

1. `review`
2. `verification`
3. 若要求可运行交付，再经过 `delivery`

只有对应门通过后才能进入：

`DONE`

---

## 14. Lightweight Mode

流程复杂度应与任务风险匹配。

简单任务不要求创建大量文档。

但即使使用轻量模式，也必须保留：

```text
UNDERSTAND
→ CHANGE
→ VERIFY
```

不能因为任务很小而跳过验证原则。

---

## 15. Dependency-Ordered Planning

非简单任务在拆分步骤前，先建立最小依赖图。

每个任务节点至少标记：

- 它依赖什么；
- 哪些任务依赖它；
- 它提供什么可验证契约；
- 依赖未完成时能否独立验证。

默认执行顺序：

```text
无未完成依赖的底层任务
→ 直接依赖它的能力
→ 集成与编排
→ UI / presentation
→ delivery
```

不要用任务列表书写顺序代替真实依赖顺序。

如果两个任务可以并行，必须确认它们：

- 不修改同一状态所有权；
- 不依赖尚未确定的共同接口；
- 可以分别验证；
- 合并时不会依赖未记录的假设。

---

## 16. Conventional Commits

仅当用户要求或授权创建 Git 提交时使用。

提交格式：

```text
<type>(optional-scope): <description>
```

允许的 `type`：

- `feat`：新增功能；使用语义化发布时通常对应 MINOR；
- `fix`：修复缺陷；使用语义化发布时通常对应 PATCH；
- `docs`：仅文档更新；
- `style`：不影响逻辑的格式或代码风格修改；
- `refactor`：既不修复缺陷也不新增功能的重构；
- `perf`：性能改进；
- `test`：添加或修正测试；
- `build`：构建系统或外部依赖变更；
- `ci`：持续集成配置或脚本变更；
- `chore`：其他不修改 `src` 或 `test` 行为的维护工作；
- `revert`：回退已有提交。

提交要求：

1. 一个提交只表达一个逻辑变化；
2. description 使用命令式、具体、可审查的表述；
3. breaking change 必须显式标记，并说明迁移影响；
4. 提交类型必须描述实际 diff，不得为了版本号选择错误类型；
5. 测试结果不进入标题，放入提交正文或交付报告；
6. 不得使用 Conventional Commits 格式掩盖混杂或未经验证的提交。
