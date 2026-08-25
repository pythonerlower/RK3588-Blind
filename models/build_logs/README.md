# Phase4 模型与 RKNN Profile 证据

本目录保存 Phase4 两个预编译 RKNN 模型的可恢复元数据和 ELF2 官方 Runtime
operator profile。模型本体继续保留在 `reference/threadcamera_end/weight/rk3588/`，
避免重复占用仓库空间。

- `baseline/`：现有 YOLOv5s / SiLU baseline。
- `relu/`：现有开源 YOLOv5s / ReLU candidate。
- `operator_profile.txt`：最终 fresh profile；`operator_profile_run1..3.txt`
  是三轮重复实验的原始证据。

限制：仓库只有预编译 `.rknn`，没有生成它们时的 Toolkit Python 控制台日志或
原始 ONNX，因此原始 convert/build log 为 **UNVERIFIED**，不能事后伪造。本阶段
保存了模型内嵌 compiler metadata、哈希、Runtime/driver 版本、tensor 契约和
`RKNN_QUERY_PERF_DETAIL` 原始输出。若后续找到原始转换工程，应以固定 commit
重新转换并补充完整 build log。
