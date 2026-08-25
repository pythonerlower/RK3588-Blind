---
name: verification
description: >
  用于任何完成声明之前的最终验证门。
  强制要求当前代码状态下的新鲜证据，检查验收标准、相关测试、
  构建和运行结果，并明确区分 VERIFIED 与 UNVERIFIED。
  没有证据不得声称功能完成、Bug 已修复或程序可以正常运行。
---

# Verification Before Completion

## 1. Iron Law

**NO COMPLETION CLAIM WITHOUT FRESH EVIDENCE.**

这是本 Skill 的最高规则。

---

## 2. Verification Is Not Testing

Testing 回答：

> 某个行为如何被验证？

Verification 回答：

> 当前状态是否足以支持我要说出的完成声明？

例如：

测试一个函数通过，不自动证明：

- 整个 Feature 完成；
- 所有 Acceptance Criteria 满足；
- 程序可运行；
- 没有回归；
- 可以交付。

---

## 3. Five-Step Verification Gate

任何完成声明前执行：

### 1. IDENTIFY

明确：

> 哪个命令、测试或观察能够证明我要声称的内容？

---

### 2. RUN

在**当前代码状态**下实际运行。

---

### 3. READ

检查：

- stdout；
- stderr；
- exit code；
- failed count；
- warning；
- runtime behavior；
- generated artifacts。

不要只看到“没有报错”就停止检查。

---

### 4. VERIFY

判断证据是否真的支持当前声明。

例如：

- build 成功只能证明能构建；
- unit test 成功只能证明相应行为；
- mock test 不证明真实第三方集成；
- startup 成功不证明完整核心路径。

---

### 5. REPORT

只陈述证据实际支持的结论。

---

## 4. Fresh Verification Rule

如果：

```text
test passed
↓
code changed
↓
claim completion
```

但没有重新验证，则流程无效。

相关代码再次修改后：

必须重新运行对应验证。

---

## 5. Verification Pyramid

根据项目执行适用层级。

### V1 — Static

例如：

- formatter；
- lint；
- type check；
- static analysis。

---

### V2 — Build

证明项目能够构建或安装。

---

### V3 — Focused Behavior

运行与当前修改直接相关的测试。

---

### V4 — Regression

运行足够范围的已有测试。

---

### V5 — Runtime

如果任务涉及可执行程序：

实际启动并运行核心路径。

---

### V6 — Acceptance Criteria

最后逐项回到原始验收标准。

这是最终关键步骤。

---

## 6. Acceptance Criteria Review

对每一条 Acceptance Criteria 标记：

- VERIFIED；
- FAILED；
- UNVERIFIED；
- NOT APPLICABLE。

不要使用：

- “基本完成”；
- “大致符合”；
- “应该没问题”。

---

## 7. Completion Levels

### LEVEL 1 — CODE COMPLETE

实现代码已经写完。

**不得视为任务完成。**

---

### LEVEL 2 — VERIFIED

相关行为已经通过当前版本的验证。

可以陈述：

> 当前实现已通过指定验证。

---

### LEVEL 3 — DELIVERABLE

除了代码行为验证，还已经确认：

- 构建 / 安装；
- 启动；
- 核心路径；
- 必要配置；
- 使用方式。

只有用户要求运行交付时，LEVEL 3 才是最终 Done。

LEVEL 3 由 `delivery` 完成。

---

## 8. UNVERIFIED Rule

当前环境缺少：

- GPU；
- 设备；
- 网络服务；
- 凭证；
- 数据库；
- 浏览器；
- OS；
- 目标架构；

导致无法验证时，必须写：

**UNVERIFIED**

并说明：

1. 未验证内容；
2. 阻塞原因；
3. 用户应执行的命令 / 操作；
4. 成功时应观察到的信号。

---

## 9. Evidence Granularity

验证证据必须与声明粒度匹配。

### 合法

```text
npm run build → exit 0
因此：项目当前能够成功构建。
```

### 非法

```text
npm run build → exit 0
因此：所有功能均正常。
```

---

## 10. Completion Checklist

在最终声明 Done 前检查：

- [ ] Goal 已满足；
- [ ] Acceptance Criteria 已逐项检查；
- [ ] 当前修改范围与任务一致；
- [ ] 相关测试已执行；
- [ ] 没有新增已知回归；
- [ ] Build / type / lint 等适用检查已执行；
- [ ] 运行要求已验证，或明确标记 UNVERIFIED；
- [ ] 最终相关代码修改后重新运行了关键验证；
- [ ] 临时 Debug 代码已清理；
- [ ] 未验证事项已明确列出。

---

## 11. Forbidden Completion Language

在没有证据时不要使用：

- fixed；
- solved；
- complete；
- fully working；
- all good；
- production ready；
- no issues；
- should work；
- probably fixed；
- looks correct。

可以使用：

> Implemented, but runtime verification is still UNVERIFIED.

或者：

> The focused regression test passes; broader integration behavior has not been verified.

---

## 12. Final Report Format

优先使用：

### Changed

修改了什么。

### Verification

实际执行了什么。

例如：

```text
pytest tests/test_parser.py
→ 18 passed
```

### Remaining

- UNVERIFIED 内容；
- 已知限制；
- 后续工作。

如果没有发现：

> None known from current verification.

不要声称：

> Absolutely no issues.

---

## 13. Exit Criteria

只有在证据支持当前结论时，Verification Gate 才通过。

若用户还要求：

- 可运行程序；
- 安装；
- 部署；
- 发布；

继续进入：

`delivery`

否则可以结束任务。
