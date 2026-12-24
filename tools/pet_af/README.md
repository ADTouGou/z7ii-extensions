# 猫狗（宠物）识别模型

模型用于从尼康 Z 7II 的 `384×256` 灰度取景帧中检测猫或狗，输出头部/眼部对焦点与框信息。当前定版为 **零路由 Gen2 `r6`（`v0.42.0-pet-gen2-r6-h3`）**，已整合进单一 `pet_af` 从核插件（`extensions/plugins/pet_af/head.c`），与原版 `v0.42.0` 的 `Z72APP.BIN` 保持 ABI 兼容，零浮点、零 `libm`，可在副 EXPEED 6（`Z72SLV.BIN`）上稳定跑在 **~30.6 ms/帧**。

## 机内定版架构（Gen2 `r6`）

三级串行 Q9 定点级联（全部编译进 `Z72SLV.BIN`，无需物种路由）：

1. **Stage 1 — `body_v3_kd`（8,036 参数）**：在完整 `384×256` 帧上粗检宠物全身框，外扩 `+8%` 裁剪放大回 `384×256` ROI。
2. **Stage 2 — `head_v3_kd`（8,036 参数）**：在放大 ROI 上精检头部框。
3. **Stage 3 — `eye_w36b8_shared`（14,402 参数，36ch/8bk）**：仅在 `head_best >= -720` 时才对 `32×32` 头部裁剪运行子像素眼部热力图推理；低置信度头框直接回传头框（`state = 1`），避免峰值延迟尖峰。

当前实机门控阈值（`extensions/plugins/pet_af/head.c`）：

- `PET_BODY_DISPLAY_GATE_Q9 = -760`
- `PET_HEAD_DISPLAY_Q9 = -840`
- `PET_EYE_STAGE_GATE_Q9 = -720`（Stage 3 眼部网络准入门槛）
- `PET_EYE_LOCK_TEST_Q9 = 200`

发布产物校验（`v0.42.0-pet-gen2-r6-h3`）：

- `Z72SLV.BIN`：`341,988 bytes`（BSS `6,799,640 bytes`），SHA-256 `3b3bbcf28b4151c4a9dbbf31e6c72c2fd83e8ce3881b03263deca52a8f3edaab`
- `Z72APP.BIN`：保持 `v0.42.0` 原版 ABI 未改动（SHA-256 `443f93c6d6820d9e694b589f1f7167299fdae3425b76dae124cadb66ab7720b1`）

## 实机 Z 7II 日志调参对比

全部数据来自真实尼康 Z 7II 机身导出的 `EXTENSIONS/Z72DG001.LOG` ~ `Z72DG006.LOG`，全程 `peer_timeouts=0`、`exception: master=none, slave=none`。

| 版本 | Stage 2 / 门控 | `slave_runs` | `peer_hits` | `valid_heads`（有效率） | `confirmed`（确认率） | `applied` | `slave_avg` / `slave_max` | `peer_avg` / `peer_max` |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `r1` (`Z72DG001`) | `head_v3_kd` (`-692/-708`) | 196 | 3 | 3 (100%) | 2 (66.7%) | 0 | 30.8 / 61.2 ms | — |
| `r2` (`Z72DG002`) | `head_v3_kd` (`-760/-820`) | 495 | 9 | 7 (77.8%) | 3 (42.9%) | 4 | **30.2 / 57.4 ms** | — |
| `r3` (`Z72DG003`) | `head-w16-kd` (`-760/-820`) | 496 | 3 | 2 (66.7%) | 0 (0%) | 0 | 41.6 / 69.3 ms | 47.5 / 98.6 ms |
| `r4` (`Z72DG004`) | `head-w16-kd` (`-800/-900`) | 947 | 56 | 45 (80.4%) | 5 (11.1%) | 3 | 43.2 / 72.2 ms | 50.0 / 137.5 ms |
| `r5` (`Z72DG005`) | `head-w16-kd` (`-780/-840`, 眼门控 `-720`) | 709 | 19 | 15 (78.9%) | 2 (13.3%) | 2 | 41.4 / 71.6 ms | 46.8 / 77.6 ms |
| **`r6` (`Z72DG006`)** | **`head_v3_kd` (`-760/-840`, 眼门控 `-720`, 关人眼 AF)** | **558** | **24** | **23 (95.8%)** | **7 (30.4%)** | **6** | **30.6 / 60.4 ms** | **37.8 / 73.8 ms** |

> 拍宠物时建议在菜单里关闭 `people_af`（人眼 AF），可避免从核争用（`Z72DG004`/`005` 中人眼 AF 均耗 `48–57 ms`、峰值可达 `177–531 ms`）。

## 离线评测指标（`FLW test`，550 帧，归一化 `384×256`）

- 原始基线（全图单次级联）：均误 `40.74 px` / 中位 `30.84 px` / `p90 92.49 px` / `both≤5px 7.82%`
- **Gen2 零路由（`Gen2_wide_single_1x`）**：均误 `12.80 px` / 中位 `2.92 px` / `p90 38.26 px` / `both≤5px 59.45%` / `both≤10px 77.09%`
  - 50% 置信预算（实际覆盖 `46.9%`）：均误 `3.61 px` / `p90 6.11 px` / `both≤5px 79.84%` / `both≤10px 95.74%`
  - 30% 置信预算（实际覆盖 `28.2%`）：均误 `4.04 px` / `p90 5.58 px` / `both≤5px 84.52%` / `both≤10px 94.84%`
- 未见 `OpenImages V7` 硬负样本（1,000 张 `val/test`）：`mean_peak=-3.0`，`p90=-0.64`，`FPR@30%thr=0.1%`

## 已归档权重与机内文件

- **机内插件源码与定点头文件**（`extensions/plugins/pet_af/`）：
  - `head.c`：Gen2 `r6` 三级零路由级联推理入口与门控逻辑
  - `pet_af_cascade_v2.h`：子像素 `3×3` soft-argmax 与眼距几何校验
  - `body_v3_kd_weights.h`：`body_v3_kd` Q9 权重（8,036 参数）
  - `head_v3_kd_weights.h`：`head_v3_kd` Q9 权重（8,036 参数）
  - `eye_w36b8_weights.h`：`eye_w36b8_shared` Q9 权重（14,402 参数）
- **归档权重**（`tools/pet_af/weights/`，含 `SHA256SUMS` 与 `FINAL_ACCEPTANCE.json`）：
  - `body_v3_kd/pet.pt` + `pet_body_cascade_v3_kd.bin`（ARM Cortex-A7 独立模块，`19,456 B`）
  - `head_v3_kd/pet.pt` + `pet_head_cascade_v3_kd.bin`（`19,456 B`）
  - `eye_w36b8_shared/pet_eye.pt` + `pet_eye-q16.bin` + `network.json` + `pet_eye_w36b8_shared.bin`（`31,184 B`）

## 公开数据集来源与目录结构

所有数据集均需自行下载并解压到同一个数据根目录（`path/to/datasets`）。使用前请核对各数据集的使用条款。`pet_data.py` 默认使用 `--sources auto`，自动识别已存在的子目录。

| 数据集 / 源 | 适用模式 | 类别与标注 | 许可 / 条款 | 期望目录（相对于数据根目录） |
| --- | --- | --- | --- | --- |
| [Oxford-IIIT Pet](https://www.robots.ox.ac.uk/~vgg/data/pets/) | `body` / `head` | 猫 + 狗，37 品种。XML 提供紧致头部框，trimap（值 `1`）生成整身框 | CC BY-SA 4.0（原图版权归原作者） | `oxford-iiit-pet/images/*.jpg`、`annotations/{trainval,test}.txt`、`annotations/xmls/*.xml`、`annotations/trimaps/*.png` |
| [Stanford Dogs](http://vision.stanford.edu/aditya86/ImageNetDogs/) | `body` | 狗，120 品种，20,580 张，官方整身 XML 框 | ImageNet 条款（限非商业研究） | `stanford-dogs/Images/`、`Annotation/`、`train_list.mat`、`test_list.mat` |
| [Tsinghua Dogs](https://github.com/dejungle/Tsinghua-Dogs)（GitHub） | `body` / `head` | 狗，130 品种，70,428 张，XML 同时含 `bodybndbox` 与 `headbndbox` | 见仓库说明 | `tsinghua-dogs/{low-resolution,high-resolution}/`、`{low-annotations,high-annotations}/`、可选 `train.lst` / `validation.lst` |
| [COCO 2017](https://cocodataset.org/) | `body`（正样本+负样本） / `head`（仅负样本背景） | `cat` / `dog` 整身框，以及无猫狗真实背景用于 5% 误报门槛校准 | CC BY 4.0（标注） | `coco/annotations/instances_{train,val}2017.json`、`coco/{train,val}2017/*.jpg` |
| CatFLW / DogFLW | `eye` / `head`（蒸馏与眼部评测） | 猫狗关键点标注 | **CC BY-NC 4.0**（仅限非商业研究） | 仅用于离线训练/评测，仓库不分发原始图像 |
| [CAT Dataset](https://www.kaggle.com/datasets/crawford/cat-dataset) / [AnimalWeb](https://opendatalab.com/OpenDataLab/AnimalWeb/download) | `eye`（蒸馏教师与共享阶段） | 猫/犬科关键点扩充数据 | 见各自来源条款 | 仅用于离线训练，仓库不分发原始图像 |
| [Open Images V7](https://docs.voxel51.com/dataset_zoo/datasets/open_images_v7.html) | 硬负样本 | 无猫狗困难背景，用于压制误报 | 见来源条款 | 仅用于离线校准/评测 |

> 划分规则：Oxford-IIIT Pet 保留官方 `test.txt` 为测试集，`trainval.txt` 按文件名哈希划分 20% 为验证集；Stanford Dogs 保留官方 `test_list.mat` 为测试集，`train_list.mat` 划分 15% 为验证集；Tsinghua Dogs 保留官方 `validation.lst` 并在无独立测试集时对半划分为验证/测试；COCO 2017 的 `val2017` 按 `image_id` 奇偶划分为验证/测试。

## 训练与回放

在仓库根目录运行。需要 Python 3.12、PyTorch、NumPy、OpenCV、SciPy（读取 Stanford Dogs `.mat`）、LLVM Clang，以及可选的 Unicorn（`--arm-parity` 仿真验证）。

```powershell
$python = 'python'
$dataset = 'path/to/datasets'
$run = 'artifacts/pet-af-body'

# 1) 生成固定点特征与框标签 cache（训练头部模型时使用 --target head --sources oxford_pet coco）
& $python -B tools/pet_af/pet_data.py $dataset "$run/cache" --target body

# 2) 训练 24 epochs，按各验证源平均单候选 AP50 选最佳权重
& $python -B tools/pet_af/train.py "$run/cache" "$run/base" --epochs 24

# 3) 导出 Q9 定点权重、编译 C 回放 DLL 并评测（加 --arm-parity 可验证 Cortex-A7 一致性）
& $python -B tools/pet_af/evaluate.py "$run/cache" "$run/base" $dataset --arm-parity
```

可选微调：

```powershell
& $python -B tools/pet_af/train.py "$run/cache" "$run/refine" --epochs 16 --weights "$run/base/pet.pt"
```

## 输出文件说明

- `pet.pt`：`tools/bird_cascade/model.py` 中 `Detector(False)` 的 PyTorch 权重。前五个输出通道依次为分数 logit、中心横纵偏移 logit、框宽高对数。
- `pet_weights.h`：定点权重、每层移位和 `PET_GATE_Q9`（在验证集无宠物负样本误报率 ≤ 5% 约束下优化单候选框 F1）。`pet-q16.bin` 为按层顺序存放的二进制权重与偏置，`network.json` 记录参数量、MACs 与校验值。
- `pet_replay.dll` / `pet_replay.so`：`pet_replay_frame` 接收连续 `384×256` 灰度字节和长度为 5 的 `int32_t` 数组，输出 `[score_q9, x, y, width, height]`；`z72_main` 用于 `tools/module.py` + Unicorn 的 Cortex-A7 逐位一致性校验。
- `metrics.json`：按来源和目标框尺寸统计浮点和定点单候选 AP50、框召回率、中心命中率与负样本误报率。

v0.42.0 原版头部 Q9 权重仍保留在 [head_weights.h](../../extensions/plugins/pet_af/head_weights.h) 供对照。实机计时和离线对比见 [增强动物识别](../../docs/enhanced-animal-detection.md)。原始试跑、级联实验和归档权重可从 [PR #28 的提交](https://github.com/JKWTCN/z7ii-extensions/tree/6070254205f48f8d97e5172b027ec75cd0886025/tools/pet_af) 查阅。
