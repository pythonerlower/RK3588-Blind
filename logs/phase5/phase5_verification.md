# Phase 5 验证报告

## 结论

Phase 5 判定为 **PERF_PASS**。最终推荐 `balanced`，不推荐把 `benchmark` 作为产品默认。

## 构建与功能验证

```bash
# 宿主机纯逻辑验证
cmake -S . -B build-host -DBUILD_RUNTIME=OFF -DBUILD_TESTING=ON
cmake --build build-host -j4
ctest --test-dir build-host --output-on-failure
# 结果：7/7 passed

# ELF2 原生构建与测试
cmake -S . -B build-phase5 -DBUILD_RUNTIME=ON -DBUILD_TESTING=ON
cmake --build build-phase5 -j4
ctest --test-dir build-phase5 --output-on-failure
# 结果：7/7 passed
```

真实摄像头 smoke：默认 `cpu_id=-1`；显式 A76 时 `cpu_id=4`，回读确认；两组均
无预处理/推理失败，worker pending=0。

错误路径：`--worker-cpus 4,4` 在解析阶段退出 1；`--worker-cpus 99` 的 affinity
设置返回 EINVAL(22)，线程池清理后退出 1，没有降级成伪绑核运行。

## 三轮重复 A/B

| 配置 | Inference P95 改善 | E2E P95 改善 | Frame Age P95 改善 |
|---|---:|---:|---:|
| A76 affinity | 9.505% / 9.173% / 9.257% | 5.469% / 5.434% / 5.427% | 12.093% / 11.965% / 11.972% |
| CPUIdle latency | 6.439% / 5.948% / 5.997% | 2.969% / 2.689% / 2.797% | 6.544% / 5.823% / 6.097% |
| 组合 | 14.734% / 14.509% / 14.434% | 7.708% / 7.660% / 7.577% | 17.058% / 16.869% / 16.747% |

三轮都改变了候选执行顺序，所有 case 退出 0、无推理/预处理失败、stock 恢复退出 0。

## 最终 stock / balanced / benchmark

| 指标 | stock | balanced | benchmark |
|---|---:|---:|---:|
| Inference P95 | 26.254 ms | 22.403 ms | 22.394 ms |
| E2E P95 | 61.463 ms | 56.698 ms | 56.672 ms |
| Frame Age P95 | 28.204 ms | 23.379 ms | 23.347 ms |
| Queue P95 | 0.074 ms | 0.013 ms | 0.013 ms |
| 最大温度 | 55.5 ℃ | 57.3 ℃ | 58.2 ℃ |

balanced 相对 stock：Inference P95 改善 14.670%，E2E P95 改善 7.752%，Frame Age
P95 改善 17.106%，温升 1.846 ℃。benchmark 的 E2E P95 仅再改善约 0.04 个百分点，
不足以抵消全锁频的功耗/热风险。

## 恢复与未验证项

- VERIFIED：最终 `stock_restore_exit=0`，所有节点回读到快照值，状态文件已清理。
- VERIFIED：SIGTERM 受控中断返回 timeout 124，内部 `PROFILE_RESTORE exit=0`，state1
  恢复 `disable=0` 且状态文件清理，证明异常退出恢复路径有效。
- VERIFIED：当前 BSP 的 iowait boost 不支持，脚本以 WARN 记录并继续。
- UNVERIFIED：systemd unit 未安装/开机启用；模板已提供，避免在路径未确定时写系统目录。
- UNVERIFIED：7×24 小时温升、功耗和 thermal throttling；本 Phase 仅支持短时性能结论。
