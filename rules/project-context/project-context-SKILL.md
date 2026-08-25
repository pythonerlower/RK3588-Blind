---
name: project-context
description: >
  用于进入已有代码库、继续跨会话工作、执行非简单修改或需要恢复
  项目历史状态时。负责渐进式上下文加载、项目状态持久化、导航路径、
  调试历史和任务进度恢复。文件系统是长期状态源，聊天记录不是。
---

# Project Context

## 1. Purpose

本 Skill 只负责：

- 恢复项目上下文；
- 找到最相关的代码与文档；
- 保存跨会话状态；
- 避免重复调试和上下文丢失；
- 为后续开发建立可靠的项目认知。

它不负责：

- 决定功能实现；
- 具体调试方法；
- 测试策略；
- 完成验证。

---

## 2. File System Is the Long-Term State

对于需要跨会话延续的项目：

**项目文件系统是可靠的长期状态源。**

重要状态不要只存在于聊天记录中。

应持久化的内容包括：

- 当前目标；
- 范围；
- Acceptance Criteria；
- 任务进度；
- 已完成项；
- 失败尝试；
- 根因结论；
- 未解决问题；
- 下一步。

原则：

> 如果某个重要结论没有写入项目状态文件，就不要假定未来会话能够可靠恢复它。

---

## 3. Progressive Context Loading

不要默认扫描整个仓库。

按任务需要逐层扩大上下文。

### 局部修改

优先顺序：

1. 目标文件；
2. 最近的测试；
3. 最近的模块说明；
4. 直接调用方 / 被调用方。

---

### 架构或跨模块任务

优先顺序：

1. 项目状态 / 计划；
2. 仓库全局映射；
3. 相关模块说明；
4. 目标代码；
5. 相关测试与配置。

---

## 4. Three-Read Navigation Goal

对于非简单项目，尽量让 Agent 通过不超过三层主要阅读恢复足够上下文：

```text
Global Map
   ↓
Module Map
   ↓
Target Source / Tests
```

如果仓库缺少这些层级，不要为了形式强制创建。

只有当文档能够实质性降低重复理解成本时才创建。

---

## 5. Recommended Project State Files

文件名不是强制要求。

若项目已有约定，遵循已有约定。

可使用：

```text
docs/
├── PROJECT_STATE.md
├── PLAN.md
├── DEBUG_LOG.md
└── architecture/
    ├── MAP.md
    └── modules/
```

也可以使用仓库已有：

- README；
- ADR；
- issue；
- TODO；
- design doc；
- changelog；
- task file。

不要仅为了符合本 Skill 重命名已有体系。

---

## 6. Project State Template

对于长期开发，可维护：

```markdown
# Project State

## Current Goal

## Acceptance Criteria

## Current Status

## Completed

## In Progress

## Known Failures

## Decisions

## Open Questions

## Next Step
```

保持简洁。

状态文件不是日报，也不是聊天记录副本。

---

## 7. Debug History

调试失败是有价值的项目状态。

对于反复出现或复杂问题，应保存：

```markdown
## Problem

## Evidence

## Hypothesis

## Experiment

## Result

## Root Cause

## Next Step
```

不要只记录：

> “试过方案 A，不行。”

必须记录为什么不行，以及该结果排除了什么。

---

## 8. Navigation Documentation

对于中大型项目，可以建立三层导航：

### Repository Level

说明：

- 顶层目录；
- 主要模块；
- 入口；
- 构建系统；
- 测试位置；
- 关键数据流。

---

### Module Level

说明：

- 模块职责；
- 公共接口；
- 主要成员；
- 依赖；
- 重要约束。

---

### File Level

只在复杂或关键源文件需要时记录：

- 文件职责；
- 非显然依赖；
- 生命周期；
- 特殊约束。

不要为每个简单文件创建模板化文档。

---

## 9. Context Before Assumptions

进入新的开发会话时：

优先从项目状态和代码恢复事实。

不要仅凭：

- 文件名；
- 记忆；
- 旧聊天；
- 通用框架经验；

猜测当前实现。

仓库事实优先于模型记忆。

---

## 10. Update Discipline

发生以下情况时，应更新项目状态：

- Goal 发生变化；
- Acceptance Criteria 改变；
- 完成一个重要阶段；
- 确认根因；
- 放弃一个重要方案；
- 新增关键限制；
- 发现已有状态文件与代码实际不一致。

小型局部修改不需要为文档制造噪音。

---

## 11. Documentation Drift

如果代码和状态文件明显冲突：

1. 先确认哪个是当前真实行为；
2. 不要盲目相信文档；
3. 修正直接受影响的状态或导航文档；
4. 不为了一个小修改重写整个文档体系。

---

## 12. Context Minimalism

避免上下文过载。

不要因为存在文档就全部加载。

每次读取都应回答：

> 这份内容会不会改变我对当前任务的判断或实现？

如果不会，暂时不加载。

---

## 13. Handoff Readiness

当任务需要暂停或移交时，状态文件至少应该让下一位执行者回答：

- 当前目标是什么？
- 已经做了什么？
- 哪些验证已经运行？
- 哪些失败是预先存在的？
- 当前最重要的问题是什么？
- 下一步是什么？

如果这些问题无法从项目中恢复，说明状态持久化不足。

---

## 14. Versioned Development Plans

当项目采用 `plan/` 文件夹保存开发计划时，每次形成新的开发规划版本，使用：

```text
plan/plan_<date>_v<version>.md
```

其中：

- `<date>` 是该版本规划形成日期，推荐使用 `YYYY-MM-DD`；
- `<version>` 是递增整数版本号。

示例：

```text
plan/plan_2026-08-17_v3.md
```

版本规则：

1. 开发规划的目标、范围、阶段划分、关键依赖或验收口径发生实质调整时，复制上一版本并创建新的 plan 文件；
2. 当前版本的开发状态、检查清单、阻塞项和验收证据只更新在当前版本 plan 中；
3. 历史 plan 保持只读，不把旧版本改写成当前结论；
4. 必须有明确方式识别当前生效版本，例如根 README、项目状态文件或 `plan/CURRENT` 指针；
5. 不因措辞、拼写或无语义格式调整创建新版本；
6. 如果项目已经存在更明确的版本化计划约定，遵循项目约定，不并行建立第二套命名体系。

创建新版本后，应在新 plan 中记录：

- 来源版本；
- 调整原因；
- 主要变化；
- 当前状态；
- 尚未完成的迁移或验证。
