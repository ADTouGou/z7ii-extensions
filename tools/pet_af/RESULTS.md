# 猫狗 AF（body）首次正式离线试跑报告

本报告记录 `feat/pet-af-training`（代码提交 `7f4321c`）在公开数据集上的一次正式离线试跑。训练、Q9 导出、主机 C 回放和 Cortex-A7 仿真均已完成；没有修改受版本控制的推理代码，也没有把数据集、cache 或模型二进制提交进仓库。

## 结论与适用范围

- 训练 24 epochs，按验证集选中的最佳 epoch 为 **18**；训练期三源平均单候选 AP50 为 **44.29%**。
- 导出并校准后的 Q9 模型与浮点模型的 AP50 相差不超过约 **0.5 个百分点**。Q9 全体验证/测试 AP50 分别为 **58.86% / 60.59%**。
- 验证集负样本误报率 **4.90%**、留出测试集 **4.70%**，均在 5% 校准预算内。
- 本次只验证 **`--target body`（整身框）**，未训练 `head` 模式，也未使用 Tsinghua Dogs。结果仅为离线指标，尚未在 Z 7II 真机上验证耗时、连续对焦或机内菜单集成。

## 环境与可复现命令

试跑在 Windows x64、Python 3.12.16、PyTorch 2.7.1+cu128、NumPy 2.5.5、OpenCV 5.1.0、SciPy 1.18.1、Unicorn 2.1.4、LLVM 23.1.7 上完成，使用 NVIDIA GeForce RTX 5070 Ti（SM 12.0）训练并回放。

```powershell
$python = 'python'
$dataset = 'path/to/datasets'
$run = 'artifacts/pet-af-body-v1'

& $python -B tools/pet_af/pet_data.py $dataset "$run/cache" --target body --max-train-neg 8000
& $python -B tools/pet_af/train.py "$run/cache" "$run/base" --epochs 24
& $python -B tools/pet_af/evaluate.py "$run/cache" "$run/base" $dataset --arm-parity
```

数据根目录的布局与各数据集合的划分规则见 [README](README.md)。cache、`pet.pt`、`metrics.json`、`training.json`、`network.json`、`pet-q16.bin` 和 `pet_weights.h` 等产物位于被 git 忽略的 `artifacts/pet-af-body-v1/`。

## 数据划分

表中为实际写入 cache 的图片数（正 / 负）。COCO 负样本只取无猫/狗的真实背景图；训练集随机采样 8,000 张，验证集与测试集各 1,000 张。

| 来源 | train 正 / 负 | val 正 / 负 | test 正 / 负 |
| --- | ---: | ---: | ---: |
| Oxford-IIIT Pet | 2,928 / 0 | 745 / 0 | 3,662 / 0 |
| Stanford Dogs | 10,185 / 0 | 1,815 / 0 | 8,580 / 0 |
| COCO 2017 | 8,291 / 8,000 | 174 / 1,000 | 175 / 1,000 |
| **合计** | **21,404 / 8,000** | **2,734 / 1,000** | **12,417 / 1,000** |

## 训练与导出结果

模型为 `Detector(False)`，输入 `384×256` 灰度，stride 8。第 18 epoch 的训练期验证 AP50 为 Oxford-IIIT Pet **60.46%**、Stanford Dogs **66.42%**、COCO **5.99%**，三源均值 **44.29%**；这些是训练期的浮点选择分，与下表经过导出和门控后的统计口径不同。

冻结 Q9 门控为 `PET_GATE_Q9 = -665`，由验证集在负样本误报率 ≤ 5% 约束下校准；测试集不参与选权重或选门控。

| 集合 | Float AP50 | Q9 AP50（门控后） |
| --- | ---: | ---: |
| val / all | 58.79% | **58.86%** |
| val / Oxford-IIIT Pet | 61.45% | **60.96%** |
| val / Stanford Dogs | 67.58% | **67.97%** |
| val / COCO | 5.53% | **5.52%** |
| test / all | 60.70% | **60.59%** |
| test / Oxford-IIIT Pet | 58.39% | **58.18%** |
| test / Stanford Dogs | 64.12% | **64.12%** |
| test / COCO | 4.27% | **3.96%** |

门控后的框级指标：

| 集合 | 图片（正 / 负） | 框召回率 | 中心命中率 | 框精确率 | 负样本误报率 |
| --- | ---: | ---: | ---: | ---: | ---: |
| val / all | 3,734（2,734 / 1,000） | 29.63% | 33.58% | 82.82% | **4.90%** |
| test / all | 13,417（12,417 / 1,000） | 28.78% | 33.35% | 84.49% | **4.70%** |

定点网络参数为 8,036，MACs 为 1,143,168，权重/偏置字节数 14,696，Q9 payload 为 16,136 字节，SHA-256 为 `28a0c4906ce0eacc63ad6c7754411c3d6840ced2cfbaa214acd6f0ab44b406d8`。

## 主机与 ARM 一致性

- `frame_feature_parity_samples = 3`：3 个留出测试帧的 `pet_replay_frame` 与特征输入路径逐位一致。
- `arm_parity_samples = 3`：3 个帧的 Unicorn ARM Cortex-A7 定点输出与 Windows 主机 C 回放逐位一致；任一不一致会由 `evaluate.py` 的断言直接失败。
- `metrics.json` 保留按来源和框尺寸分组的原始评测数据，`training.json` 保留 24 epochs 曲线。

## 已知限制

FP32 与 Q9 基本一致，说明目前的主要瓶颈是检测/泛化能力，而不是导出量化。COCO 负背景上的误报约束会把门控收紧，猫狗正样本的框召回率目前约三成，COCO 正样本 AP50 仍低。后续可在独立分支评估 `head` 模式、更多数据源或不同负样本策略；这些都不属于本次已验证范围，本次结果也不应直接视为可发布的机内宠物 AF 权重。
