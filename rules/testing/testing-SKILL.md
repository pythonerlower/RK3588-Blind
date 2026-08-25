---
name: testing
description: >
  用于为功能、新行为、Bug 修复、重构和集成设计可执行验证。
  采用 Verification-Driven Development：优先定义行为和验收方式，
  能自动化时优先使用失败测试与回归测试；对于 UI、配置、环境、
  Docker 和第三方集成允许使用 smoke test、runtime probe 等替代。
---

# Testing

## 1. Purpose

Testing 回答：

> 如何证明某个行为正确或某个回归不会再次发生？

它不负责：

> 是否已经有资格宣布整个任务完成？

最终完成门由 `verification` 负责。

---

## 2. Verification-Driven Development

通用原则：

**先定义验证方法，再实现行为。**

不要求所有项目机械执行 Unit-Test-First。

根据任务类型选择最合适的可执行证据。

---

## 3. Test Selection Hierarchy

优先选择最靠近目标行为、成本合理的验证方式。

可使用：

1. Unit Test
2. Regression Test
3. Integration Test
4. Contract Test
5. CLI Test
6. API Test
7. UI / Browser Test
8. Smoke Test
9. Runtime Probe
10. Build / Start Verification
11. Benchmark
12. 人工但可重复的验收步骤

自动化程度越高越好，但不能为了自动化制造不合理复杂度。

---

## 4. RED → GREEN → REFACTOR

对于以下任务优先使用：

- Bug；
- 算法；
- 数据处理；
- 解析；
- API；
- 核心业务逻辑；
- 可稳定复现的纯逻辑行为。

### RED

先建立能够暴露缺失行为或 Bug 的测试。

运行并确认：

- 测试确实失败；
- 失败原因与目标问题一致。

---

### GREEN

编写满足当前行为的最小实现。

重新运行测试。

确认新测试通过。

---

### REFACTOR

行为稳定后再整理结构。

重构后重新运行相关测试。

---

## 5. When Strict TDD Is Not Appropriate

以下场景允许不先写传统单元测试：

- UI 原型；
- CSS / 布局；
- Docker；
- Shell；
- 配置；
- 部署流程；
- 第三方服务集成；
- 环境初始化；
- 硬件或外部系统依赖；
- 一次性探索 Spike。

但必须选择其他**可执行验证**，例如：

```text
build
+ startup
+ smoke test
```

或者：

```text
request
→ service
→ expected response
```

---

## 6. Test the Behavior, Not the Implementation

测试优先关注：

- 输入；
- 输出；
- 对外行为；
- 错误语义；
- 边界条件；
- 契约。

避免过度绑定：

- 私有函数；
- 内部变量；
- 临时实现细节；
- 调用次数；
- 无必要的 mock。

否则测试会阻碍安全重构。

---

## 7. Bug Regression Rule

每个可自动化的 Bug 修复都应优先留下：

**能够在修复前失败、修复后通过的回归测试。**

如果无法自动化，至少留下：

- smoke test；
- validation script；
- runtime guard；
- 可重复复现步骤。

---

## 8. Boundary Cases

根据任务主动考虑适用的边界：

- 空输入；
- null / None；
- 非法格式；
- 超大输入；
- 最小值 / 最大值；
- 重复输入；
- 超时；
- IO 失败；
- 网络失败；
- 权限失败；
- 并发访问；
- 部分成功；
- 第三方异常；
- 状态恢复。

不要求机械测试所有边界。

测试应针对真实风险。

---

## 9. Mock Discipline

Mock 用于隔离不可控依赖，不应成为现实行为的替代品。

关键原则：

**Mock Pass ≠ Real Integration Pass**

对于关键集成路径，条件允许时至少增加：

- contract test；
- integration test；
- smoke test；
- staging / local runtime probe。

---

## 10. Test Scope

### Focused Test

首先运行与当前修改直接相关的测试。

### Regression Test

随后运行足够范围的已有测试，确认没有明显回归。

### Full Suite

仅在：

- 风险较高；
- 改动范围大；
- 发布前；
- 项目规模允许；

时执行完整测试集。

不要把全量测试当成每个小修改的固定仪式。

---

## 11. Pre-Existing Test Failures

如果修改前测试已失败：

记录：

**PRE-EXISTING FAILURE**

修改后判断：

- 是否保持原状；
- 是否新增失败；
- 是否意外修复；
- 是否影响当前任务验证。

---

## 12. Test Quality

好的测试应该：

- 可重复；
- 失败原因清晰；
- 验证真实行为；
- 尽量少依赖非确定性；
- 不把无关实现细节写死；
- 能作为未来回归保护。

避免：

- 永远不会失败的断言；
- 只验证函数被调用；
- 大量脆弱 mock；
- 依赖执行顺序；
- 时间敏感但没有容差；
- 仅为覆盖率制造无价值测试。

---

## 13. Test Naming

测试名称应描述：

```text
condition → expected behavior
```

例如：

```text
returns_error_when_config_is_missing
preserves_order_when_duplicate_items_exist
rejects_invalid_token
```

名称应该帮助未来开发者理解系统契约。

---

## 14. Performance Verification

如果任务涉及性能：

先建立基线。

至少记录：

- 测试输入；
- 环境；
- 指标；
- 多次测量；
- 修改前后结果。

不要根据一次测量宣称性能提升。

---

## 15. Test Result Reporting

报告测试时必须说实际执行结果。

例如：

```text
pytest tests/test_parser.py
→ 18 passed
```

不要写：

> Tests should pass.

如果无法运行：

标记：

**UNVERIFIED**

并转交 `verification` 统一处理未验证事项。

---

## 16. Exit Criteria

Testing 阶段结束时，应知道：

- 哪个行为被验证；
- 使用了什么测试层级；
- 哪些回归得到保护；
- 哪些行为仍未验证。

之后进入：

`review` 或 `verification`
