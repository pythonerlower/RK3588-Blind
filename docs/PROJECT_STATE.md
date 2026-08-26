# Project State

## Current Goal

Phase 10 工程收口已完成：配置与启动方式以 `config/default.yaml` 为主入口，
`scripts/start.sh` 为唯一启动脚本，Phase 1-9 的实测结论沉淀到
`docs/architecture.md`、`docs/benchmark.md`、`docs/open_source_adoption.md`，
`README.md` 与本文件提供项目最终形态。本阶段不再引入新模型或新依赖，仅做
工程整理、文档收口与 License / 分发合规梳理。

## Acceptance Criteria

- `scripts/start.sh` 在 ELF2 上能完成依赖检查、应用 balanced profile、
  启动 `yolov5_phase9`、并在退出时无条件恢复 stock。
- `config/default.yaml` 任意字段修改后，`scripts/start.sh` 与 `docs/architecture.md`
  仍能描述同一行为，不出现两个事实源。
- `docs/architecture.md` 必须完整列出每个静态库的职责边界、状态机、宏组合。
- `docs/benchmark.md` 必须把 Phase 1-9 的关键结论统一成可被外部复现的命令。
- `docs/open_source_adoption.md` 必须包含上游 commit / version、License、
  复用方式与 ELF2 适配点；对外分发合规说明必须明确。
- `README.md` 顶部必须直接给出 Phase 10 入口命令、ELF2 依赖、构建步骤。

## Current Status

Phase 10 已完成工程整理；Phase 9 在 ELF2 板端三轮实测仍为 **FINAL_PASS**。
所有交付文件均已纳入 `phase10` 分支，可作为最终交付基线。

## Completed

- 新增 `config/default.yaml`：runtime / model / safety / audio / media /
  profile / logging 共七区段。
- 新增 `scripts/start.sh`：依赖检查 + balanced profile + 主程序 + stock
  恢复 trap。
- 新增 `docs/architecture.md`：模块拓扑、数据流、模块依赖表、状态机、
  资源分配、配置契约、可恢复性。
- 新增 `docs/benchmark.md`：测试环境、验收方法、Phase 1-9 关键结果、
  Phase 9 三轮实测、复现命令、不可作为证据的结论。
- 新增 `docs/open_source_adoption.md`：上游 commit / version、License、
  复用方式、ELF2 适配要点、对外分发说明。
- 更新 `README.md`：项目入口、文件结构、运行示例、Phase 10 文档索引。
- 更新 `docs/PROJECT_STATE.md`：Current Goal 转为 Phase 10；Next Step
  指向分发/合规等真正交付动作。

## Decisions

- 任何字段最终来源都是 `config/default.yaml`；CLI 覆盖只允许在
  `scripts/start.sh` 顶部以常量表达。
- `phase10` 分支一个提交对应一个逻辑变化，与 Constitution 第 17 条一致。
- 对外分发必须连同 `eSpeak-ng`、`YOLOv5` 原始 License；模型二进制不进仓库。
- 任何对外数字必须能由 `reports/phaseN_*` 三件套重新生成。

## Known Limitations

- 30 分钟以上媒体稳定性、掉电文件尾部尚未验证。
- 真实道路 DANGER ROI 实景证据未完成（当前为合成 bbox + 真人现场 5 条命令 3/5）。
- ONNX Runtime 内部线程与 A76 的 affinity 单变量 A/B 尚未完成。
- eSpeak-ng 对外分发的 GPL 合规尚未进入最终发布审查。
- `docs/OPEN_SOURCE.md` 为历史阶段记录，与 `docs/open_source_adoption.md`
  共同保留，新内容只追加到 `open_source_adoption.md`。

## Next Step

后续真正交付动作：

1. 执行 30 分钟以上 ELF2 长稳验证，并入 `logs/phase10/`。
2. 完成 eSpeak-ng GPL 合规审查与对外分发策略。
3. 增加真实道路目标 DANGER ROI 实景证据。
4. 整理面试主线文档并挂到 `docs/interview_mainline.md`。
