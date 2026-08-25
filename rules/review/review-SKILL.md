---
name: review
description: >
  用于实现完成后的代码审查。严格分为两阶段：
  先检查 Requirement Compliance，确认实现的是正确需求；
  再检查 Engineering Quality，关注 correctness、regression、
  error handling、edge cases、coupling、security、observability
  和变更范围。需求正确性优先于代码风格。
---

# Review

## 1. Purpose

Review 回答两个不同的问题：

1. **做的是不是正确的东西？**
2. **这个实现是否具有足够的工程质量？**

顺序必须是：

```text
Requirement Compliance
        ↓
Engineering Quality
```

不能颠倒。

---

## 2. Review A — Requirement Compliance

首先重新读取：

- 用户原始目标；
- Goal；
- Expected Behavior；
- Non-Goals；
- Acceptance Criteria。

逐项检查实际实现。

---

## 3. Under-Implementation

寻找遗漏：

- 某个 Acceptance Criteria 没实现；
- 错误路径没处理；
- 只实现 happy path；
- 配置未同步；
- 调用方未更新；
- 新功能缺少必要入口；
- 测试覆盖了实现但没有覆盖真实需求。

---

## 4. Over-Implementation

寻找范围膨胀：

- 新增用户没有要求的功能；
- 顺便重构无关模块；
- 引入不必要依赖；
- 更换框架；
- 大范围 rename；
- 改变公共接口；
- 修改无关配置；
- 自动格式化整个仓库。

如果不是实现 Goal 的必要条件：

优先删除或拆分。

---

## 5. Review B — Engineering Quality

确认需求实现正确后，再检查工程质量。

优先级从高到低：

1. Correctness
2. Regression
3. Error Handling
4. Edge Cases
5. Resource / State Lifecycle
6. Concurrency
7. Security-Sensitive Behavior
8. Observability
9. Coupling
10. Duplication
11. Complexity
12. Style

不要让样式问题淹没 correctness 问题。

---

## 6. Correctness

重点检查：

- 条件是否正确；
- 数据转换是否正确；
- 状态更新是否完整；
- 错误路径是否返回正确结果；
- 边界条件是否有 off-by-one；
- null / None 是否安全；
- 控制流是否遗漏；
- 异步行为是否正确等待；
- 生命周期是否正确。

---

## 7. Error Handling

检查：

- 是否吞异常；
- 是否忽略关键返回值；
- 是否将失败转换为伪成功；
- 错误信息是否足以诊断；
- 是否区分可恢复与不可恢复错误；
- cleanup 是否在失败路径执行。

---

## 8. Existing Contracts

检查是否意外改变：

- API；
- CLI；
- 文件格式；
- 配置；
- 数据结构；
- 返回值；
- 错误语义；
- 默认行为。

不兼容变化必须是显式、必要的。

---

## 9. State and Resource Lifecycle

根据项目检查：

- 文件句柄；
- socket；
- stream；
- database transaction；
- lock；
- thread / task；
- temporary file；
- cache；
- connection；
- memory-heavy object。

确保：

- 创建；
- 使用；
- 失败；
- 释放 / 清理；

路径一致。

---

## 10. Concurrency

仅在涉及共享状态、异步、线程或多进程时检查：

- race condition；
- atomicity；
- deadlock；
- ordering；
- cancellation；
- timeout；
- shared mutable state；
- retry duplication。

不要给不涉及并发的代码强加并发设计。

---

## 11. Security-Sensitive Review

适用时检查：

- 输入验证；
- 命令注入；
- SQL 注入；
- 路径遍历；
- 未授权访问；
- secret 泄漏；
- 敏感日志；
- 不安全反序列化；
- 权限扩大；
- 任意文件覆盖。

不要无根据地声称“安全”。

---

## 12. Observability

关键失败路径应能判断：

> 在哪里失败？为什么失败？

根据项目选择：

- log；
- structured error；
- exit code；
- metric；
- trace；
- status；
- debug diagnostic。

避免为了日志而制造噪音。

---

## 13. Dependency Review

新增依赖前检查：

1. 标准库能否完成？
2. 项目现有依赖能否完成？
3. 新依赖解决什么具体问题？
4. 是否显著增加部署 / 体积 / 供应链复杂度？
5. 是否只为了少量简单功能？

如果价值不足，避免新增。

---

## 14. Complexity Review

复杂度阈值是**信号，不是通用硬门槛**。

关注：

- 文件过大导致职责不清；
- 函数过长导致无法独立测试；
- 嵌套过深；
- 分支过多；
- 单函数承担多个领域职责。

若项目已有：

- complexity lint；
- formatter；
- style guide；
- CI rule；

优先遵循项目配置。

不要使用统一的“200 行函数”之类阈值覆盖所有语言。

---

## 15. Comments

优先写解释：

**为什么这样做。**

避免注释重复代码字面含义。

值得注释的内容：

- 非显然约束；
- workaround；
- 算法理由；
- 兼容性原因；
- 时序要求；
- 第三方异常行为。

---

## 16. Change Scope Review

最终检查 Diff：

> 每一处变化是否与当前任务有关？

重点寻找：

- 临时 debug 输出；
- 注释掉的旧代码；
- IDE 文件；
- 无关格式化；
- 临时测试数据；
- 无关 rename；
- 被意外修改的配置；
- 用户原有修改被覆盖。

---

## 17. Review Severity

建议按严重程度报告：

### BLOCKER

会导致：

- 功能错误；
- 数据损坏；
- 安全问题；
- 明显回归；
- 无法交付。

### IMPORTANT

高概率引起：

- 边界错误；
- 可维护性问题；
- 关键可观测性缺失；
- 资源泄漏；
- 难以恢复的问题。

### SUGGESTION

- 风格；
- 命名；
- 小型结构改善；
- 非必要优化。

---

## 18. Review Exit Criteria

Review 结束前确认：

- 需求没有明显遗漏；
- 没有无理由范围膨胀；
- 没有已知 correctness blocker；
- Diff 范围合理；
- 关键风险已指出；
- 需要修改的问题已处理或明确保留。

然后进入：

`verification`

---

## 19. Structural Complexity Signals

每次非简单审查都要根据变更范围核查以下信号：

### Oversized File

单文件是否承担多个独立职责，导致修改一个行为必须理解无关区域。

### Long Function

函数是否混合解析、状态变更、I/O、错误处理和展示，因而无法独立验证。

### Excessive Branching

分支是否表达隐含状态机，或产生难以覆盖的组合路径。

### Circular Dependency

模块是否直接或间接互相依赖，使初始化、测试、替换或复用顺序不稳定。

### Privilege Boundary Violation

展示层或低权限层，例如 desktop renderer / browser client，是否绕过受控接口直接访问主进程、系统、文件、凭证或核心能力。

### Duplicated Business Logic

同一规则是否在多个模块独立实现，并可能随修改发生语义漂移。

### Multiple Writable Sources of Truth

同一状态是否由多个位置独立写入，且没有明确所有者、同步或冲突解决机制。

发现上述信号时：

1. 说明具体位置和实际风险；
2. 判断它是当前变更引入、已有问题还是必要复杂度；
3. 优先提出最小结构修正；
4. 不因发现复杂度信号就自动扩大为全仓库重构；
5. 若暂不修复，记录后续条件和风险。
