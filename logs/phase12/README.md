# Phase12：输入负载 × NPU核心数矩阵研究

## 目标

验证“增加NPU核心数何时有收益、何时只会摊薄负载并增加资源成本”。Phase12只做性能
实验，不修改Phase11功能和事件逻辑。

## 既有阶段审计

- Phase3：做过单路固定30 FPS的1/2/3 worker对照，结论是1 worker已满足输入。
- Phase4：模型算子和SiLU/ReLU实验，没有FPS×核心数矩阵。
- Phase5：CPU/NPU governor、DDR、CPUIdle和CPU affinity，没有该矩阵。

## 矩阵

```text
FRONT/NEAR FPS：5/5、15/15、30/5、30/15、30/30
NPU worker：1、2、3
总计：15 cases
```

原始产物写入 `logs/phase12/matrix/`，最终结论写入本目录的Markdown报告。

## 文件

- `phase12_analysis.md`：阶段审计、矩阵结论、原因验证和外部资料。
- `matrix_results.md` / `matrix_results.csv`：15个case的统一汇总。
- `matrix/`：首轮矩阵的raw、NPU load和系统遥测。
- `repeat1/`：5+5、30+15、30+30边界点复测及RKNPU内存节点检查。

