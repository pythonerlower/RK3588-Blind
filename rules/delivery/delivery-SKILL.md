---
name: delivery
description: >
  用于用户要求可运行、可安装、可部署或可发布的软件结果。
  在代码行为已经通过 review 和 verification 后，检查依赖、
  构建、安装、启动、配置、核心用户路径、日志、迁移、
  secrets 和可重复运行方式。Code Complete 不等于 Deliverable。
---

# Delivery

## 1. Purpose

Delivery 回答：

> 这份代码能否在目标环境中被用户真正运行和使用？

只有当用户要求：

- 可运行程序；
- 项目交付；
- 安装包；
- 服务部署；
- Docker；
- Release；
- 可重复运行环境；

时才需要完整 Delivery Gate。

---

## 2. Precondition

进入 Delivery 前应已经完成：

```text
IMPLEMENT
→ TEST
→ REVIEW
→ VERIFICATION
```

Delivery 不替代前面的正确性验证。

---

## 3. Core Principle

**Code Complete ≠ Verified ≠ Deliverable**

### Code Complete

代码写完。

### Verified

目标行为有验证证据。

### Deliverable

目标环境中可以：

- 安装 / 构建；
- 启动；
- 执行核心路径；
- 按明确方式配置和重复运行。

---

## 4. Delivery State Machine

```text
DEPENDENCIES
    ↓
BUILD / INSTALL
    ↓
CONFIGURE
    ↓
START
    ↓
CRITICAL PATH
    ↓
LOG / ERROR CHECK
    ↓
REPRODUCIBILITY
    ↓
DELIVERABLE
```

---

## 5. Dependencies

确认：

- 依赖清单存在；
- 版本要求明确；
- 安装命令可执行；
- 不依赖未说明的本地状态；
- 外部服务依赖已说明；
- 必要 runtime 已说明。

根据项目检查：

- `requirements.txt`
- `pyproject.toml`
- `package.json`
- `Cargo.toml`
- `go.mod`
- `CMakeLists.txt`
- Dockerfile
- lockfile

不强制指定格式。

---

## 6. Build / Install

实际执行适用命令。

目标：

> 从合理干净的项目状态可以完成构建或安装。

检查：

- exit code；
- fatal error；
- missing dependency；
- generated artifact；
- warnings that may block runtime。

如果当前环境无法完成：

标记：

**UNVERIFIED**

---

## 7. Configuration

确认必要配置：

- 环境变量；
- 配置文件；
- endpoint；
- database；
- model path；
- port；
- credential；
- filesystem path。

要求：

- 必需项明确；
- 默认值合理；
- 示例配置与代码一致；
- 不依赖只有开发者知道的隐藏步骤。

---

## 8. Secrets

禁止将以下内容硬编码进仓库：

- password；
- token；
- API key；
- private key；
- credential；
- 真实生产 secret。

应使用适当方式：

- environment variable；
- secret manager；
- local ignored file；
- CI secret。

示例配置只能放占位符。

---

## 9. Startup

实际启动程序。

至少确认：

- 进程能够启动；
- 没有立即 Crash；
- 没有 fatal exception；
- 没有明显无限重启；
- 所需端口 / 资源可用；
- readiness / health 信号合理。

“Build Pass” 不等于 “Startup Pass”。

---

## 10. Critical User Path

至少执行一次最核心用户流程。

### CLI

```text
input
→ command
→ expected output
```

### API

```text
request
→ server
→ expected response
```

### Web

```text
start
→ page load
→ primary interaction
```

### Data Pipeline

```text
input
→ process
→ output artifact
```

### Desktop / Service

```text
launch
→ initialize
→ primary operation
```

不要只验证启动画面。

---

## 11. Runtime Logs

检查启动和核心路径中的：

- fatal；
- traceback；
- repeated exception；
- severe warning；
- permission failure；
- retry storm；
- connection failure。

未解释的严重运行日志会降低交付等级。

---

## 12. Persistent Data and Migration

如果修改涉及：

- database；
- schema；
- serialized file；
- cache format；
- persistent state；

必须考虑：

- 旧数据；
- migration；
- backward compatibility；
- partial failure；
- rollback / recovery。

不得只在空数据库上验证后声称可升级。

---

## 13. Ports, Files and Permissions

根据项目检查：

- 端口冲突；
- 文件路径；
- 写权限；
- 临时目录；
- working directory；
- relative path assumptions；
- container volume；
- user permission。

避免只在开发者特定目录下工作。

---

## 14. Reproducibility

最终应该能够回答：

> 从项目根目录开始，一个新用户需要执行哪些步骤才能得到相同结果？

至少覆盖：

1. 安装依赖；
2. 配置；
3. 构建；
4. 启动；
5. 验证核心行为。

步骤应尽可能短且准确。

---

## 15. Environment Matrix

如果项目明确支持多个环境：

例如：

- Windows / Linux / macOS；
- CPU / GPU；
- x86 / ARM；
- Docker / native；

不要因为只验证一个环境就声称所有环境可用。

报告：

```text
Windows 11: VERIFIED
Ubuntu 24.04: UNVERIFIED
ARM64: UNVERIFIED
```

---

## 16. Delivery Checklist

- [ ] Dependencies are explicit
- [ ] Build / install succeeds
- [ ] Required configuration is documented
- [ ] Secrets are not embedded
- [ ] Application starts
- [ ] Critical user path succeeds
- [ ] No unexplained fatal runtime errors
- [ ] Persistent-data changes are handled
- [ ] Reproduction steps are clear
- [ ] Unsupported / unverified environments are identified

---

## 17. Delivery Report

最终报告优先包含：

### Run

如何启动。

### Verified Environment

在哪个环境验证。

### Critical Path

实际验证了什么用户流程。

### Configuration

必要配置。

### Remaining / UNVERIFIED

哪些环境或集成仍未验证。

---

## 18. Exit Criteria

只有用户能够根据明确步骤：

- 构建 / 安装；
- 启动；
- 完成核心路径；

并且所有未验证事项被明确标记时，才可以称：

**DELIVERABLE**

否则最多只能称：

**VERIFIED IMPLEMENTATION**
