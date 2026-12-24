# 猫狗（宠物）识别模型

模型用于从尼康 Z 7II 的 `384×256` 灰度取景帧中检测猫或狗，输出头部/眼部对焦点与框信息。当前定版为 **零路由 Gen2 `r11`（`v0.42.0-pet-gen2-r11-h900`）**，已整合进单一 `pet_af` 从核插件（`extensions/plugins/pet_af/head.c`），零浮点、零 `libm`，可在副 EXPEED 6（`Z72SLV.BIN`）上稳定跑在 **~29.8 ms/帧（峰值 `57.7 ms`）**。

本版同时打通了**副处理器（`Z72SLV.BIN`）→ 主控（`Z72APP.BIN`）→ 导出日志（`Z72DGxxx.LOG`）的 Q9 遥测通道**，复用 64 字节共享 mailbox 中 `PET` 原本闲置的 `reply->work` 字段，**不改变 mailbox 布局**，直接输出阶段通过率、头部 Q9 直方图、各阶段历史最高分与末帧快照。

## 机内定版架构（Gen2 `r11`）

三级串行 Q9 定点级联（无需物种路由）：

1. **Stage 1 — `body_v3_kd`（8,036 参数）**：在完整 `384×256` 帧上粗检宠物全身框，命中（`>= -760`）后外扩 **`+28%` 边距并强制等比 `3:2` 框**（对齐 `384×256` 画幅比例，防止裁掉猫耳朵/压扁猫脸），再裁剪放大回 `384×256` ROI。
2. **Stage 2 — `head_v4_cam_kd`（8,036 参数，相机域退化蒸馏）**：以 55k `WideDetector` 教师（看干净图）→ 8k 学生（看模拟 Z 7II 灰度 ISP 退化图：低对比/逆光、高感噪点、运动模糊、局部遮挡）蒸馏微调，**零增加参数量与推理耗时**。
3. **Stage 3 — `eye_w36b8_shared`（14,402 参数，36ch/8bk）**：仅在 `head_best >= -720` 时对 `32×32` 头部裁剪运行子像素眼部热力图推理；低置信度头框直接回传头框（`state = 1`），避免峰值延迟尖峰。

当前实机门控阈值（`extensions/plugins/pet_af/head.c`）：

- `PET_BODY_DISPLAY_GATE_Q9 = -760`
- `PET_HEAD_DISPLAY_Q9 = -900`（`r10` 遥测证实 `-900..-840` 区间含有大量高质量候选，`r11` 放宽后 `valid_heads` 仍保持 `21/21 = 100.0%`）
- `PET_EYE_STAGE_GATE_Q9 = -720`（Stage 3 眼部网络准入门槛）
- `PET_EYE_LOCK_TEST_Q9 = 200`

发布产物校验（`v0.42.0-pet-gen2-r11-h900`，**需成对更新 `Z72APP.BIN` 与 `Z72SLV.BIN`**）：

- `Z72APP.BIN`：`958,904 bytes`（BSS `10,166,068 bytes`），SHA-256 `5317254d8b53b38c37b7eb988f5eb2e0fd9c98a94152c45760dccafe91bbd1f0`
- `Z72SLV.BIN`：`342,180 bytes`（BSS `6,799,640 bytes`），SHA-256 `6976512379e82389a54ddd68c884e73637970b158f12799d1c7d9372d92c5658`

## 副处理器遥测提取方法（`reply->work` → `Z72DGxxx.LOG`）

### 1. 为什么这样设计（零 ABI 扩张）

共享邮箱 `struct z72_subject_af_mailbox` 要求 `reply` 严格控制在 **64 字节单缓存行**内。`Bird` 和 `People` 使用 `reply->work`（20 字节），而 `PET` 原本未使用该字段。因此直接复用 `reply->work` 回传每帧推理遥测，无需改动邮箱大小或偏移，即可让副处理器内部状态出现在主控导出日志 `[pet_af]` 段中。

### 2. 协议打包格式（`Z72_PET_WORK_TAG = 0x32544550u`，定义于 `extensions/sdk/core/subject_af_peer.h`）

副处理器 `extensions/plugins/pet_af/head.c` 的 `pet_report_work()` 每次推理结束后调用 `z72_subject_af_report_work(&work)`：

| 字段 | 位布局 | 含义 |
| --- | --- | --- |
| `tag` | 32-bit | 固定 `Z72_PET_WORK_TAG` (`0x32544550u`)，主控据此识别为 `PET` 遥测包 |
| `rows` | `[15:0]` / `[31:16]` | `int16_t body_q9` / `int16_t head_q9`（**注意：记录真实最高分，即使低于门控阈值也上报**，用于构造直方图） |
| `assisted` | `[15:0]` / `[31:16]` | `int16_t eye_l_q9` / `int16_t eye_r_q9`（未运行 Stage 3 时填 `-32768`） |
| `core_mask` | bit `0..6` | `bit0`: `body_pass`、`bit1`: `head_pass`、`bit2`: `eye_ran`、`bit3`: `eye_lock`、`bit4`: `geom_ok`、`bit6..5`: `state`（`0`=miss, `1`=head, `2`=eye_lock） |
| `target` | `[15:0]` / `[31:16]` | `uint16_t cx` / `uint16_t cy`（输出中心像素坐标） |

### 3. 主控聚合与导出（`extensions/sdk/core/subject_af_peer.c`）

1. 主控在 `peer_detect()` 收到 `reply->sequence == sequence` 且 `model == Z72_SUBJECT_AF_PET` 时，拷贝 `struct z72_subject_af_work pw = reply->work;` 并调用 `pet_diag_record(&pw)` 累加计数、更新各阶段最大值和分数直方图。
2. 在设定菜单底部执行 **「导出日志」**（`Export log`）时，`z72_pet_af_peer_timing()` 将以下字段写入 `EXTENSIONS/Z72DGxxx.LOG` 的 `[pet_af]` 段（`dbg_reports` 与 `slave_runs` 应为 100% 一一对应）：
   - 阶段计数：`dbg_reports`、`dbg_body_pass`、`dbg_head_pass`、`dbg_eye_ran`、`dbg_eye_lock`
   - 头部 Q9 直方图：`dbg_head_ge_m900`、`dbg_head_ge_m840`、`dbg_head_ge_m800`、`dbg_head_ge_m720`、`dbg_head_ge_m600`
   - 峰值与末帧快照：`dbg_body_max_q9`、`dbg_head_max_q9`、`dbg_eye_max_q9`、`dbg_last_body_q9`、`dbg_last_head_q9`、`dbg_last_eye_l_q9`、`dbg_last_eye_r_q9`、`dbg_last_geom_ok`、`dbg_last_state`

> 提示：由于 `diagnostics.h` 仅提供 `z72_diagnostics_u32` 和 `z72_diagnostics_text`，负 Q9 分数通过 `pet_diag_i32()` 用纯 32 位无符号转换（避免引入 64 位软除库）格式化为十进制字符串后写出。另外在 LLVM 23 Windows 工具链编译 `Z72APP.BIN` 时，如遇无关文件 `menu.c` 的 `__aeabi_memclr` 未定义错误，可在构建脚本中注入逐字节清零 shim。

## 实机 Z 7II 日志调参对比

全部数据来自真实尼康 Z 7II 机身导出的 `EXTENSIONS/Z72DG001.LOG` ~ `Z72DG011.LOG`，全程 `peer_timeouts=0`、`exception: master=none, slave=none`。

| 版本 | Stage 2 / ROI / 门控 | `slave_runs` | `peer_hits` | `valid_heads`（有效率） | `confirmed` | `applied` | `slave_avg` / `slave_max` | `peer_avg` / `peer_max` |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `r1` (`Z72DG001`) | `head_v3_kd` (`8%`, `-692/-708`) | 196 | 3 | 3 (100%) | 2 | 0 | 30.8 / 61.2 ms | — |
| `r2` (`Z72DG002`) | `head_v3_kd` (`8%`, `-760/-820`) | 495 | 9 | 7 (77.8%) | 3 | 4 | 30.2 / 57.4 ms | — |
| `r3` (`Z72DG003`) | `head-w16-kd` (`8%`, `-760/-820`) | 496 | 3 | 2 (66.7%) | 0 | 0 | 41.6 / 69.3 ms | 47.5 / 98.6 ms |
| `r4` (`Z72DG004`) | `head-w16-kd` (`8%`, `-800/-900`) | 947 | 56 | 45 (80.4%) | 5 | 3 | 43.2 / 72.2 ms | 50.0 / 137.5 ms |
| `r5` (`Z72DG005`) | `head-w16-kd` (`8%`, `-780/-840`, 眼门控) | 709 | 19 | 15 (78.9%) | 2 | 2 | 41.4 / 71.6 ms | 46.8 / 77.6 ms |
| `r6` (`Z72DG006`) | `head_v3_kd` (`8%`, `-760/-840`, 眼门控) | 558 | 24 | 23 (95.8%) | 7 | **6** | 30.6 / 60.4 ms | 37.8 / 73.8 ms |
| `r7` (`Z72DG007`) | `head_v3_kd` (快追跳 Stage 1 + EMA, 95% AF-C) | 456 | 15 | 13 (86.7%) | 2 | 2 | **29.4 / 32.8 ms** | **36.3** / 93.5 ms |
| `r8` (`Z72DG008`) | `head_v4_cam_kd` (`8%`, `-760/-840`, +遥测) | 614 | 11 | 10 (90.9%) | 1 | 0 | 30.2 / 60.2 ms | 36.8 / 65.8 ms |
| `r9` (`Z72DG009`) | `head_v3_kd` (`8%`, `-760/-840`, +遥测) | 579 | 13 | 11 (84.6%) | 2 | 2 | 30.2 / 60.6 ms | 36.6 / 65.6 ms |
| `r10` (`Z72DG010`) | `head_v4_cam_kd` (`28% 3:2`, `-760/-840`, +遥测) | 408 | 8 | **8 (100.0%)** | 3 | 0 | 29.8 / 59.4 ms | 37.7 / 68.0 ms |
| **`r11` (`Z72DG011`)** | **`head_v4_cam_kd` (`28% 3:2`, `-760/-900`, +遥测)** | **459** | **21 (4.6%)** | **21 (100.0%)** | **4** | **3** | **29.8 / 57.7 ms** | **37.4 / 66.0 ms** |

> 拍宠物时建议在菜单里关闭 `people_af`（人眼 AF），可避免从核争用（`Z72DG004`/`005` 中人眼 AF 均耗 `48–57 ms`、峰值可达 `177–531 ms`）。遥测同时显示 `r8`–`r11` 中 `dbg_eye_lock` 均为 `0`（`dbg_eye_max_q9` 为 `-519` ~ `-1,382`，低于 `+200` 门控），当前所有实机 `applied` 均来自头框（`state=1`）。

## 离线评测指标

### Stage 2 相机域退化蒸馏（`head_v3_kd` vs `head_v4_cam_kd`，同为 8,036 参数）

| 指标 | `head_v3_kd` (`r6`/`r9`) | **`head_v4_cam_kd` (`r11`)** | 变化 |
| :--- | ---: | ---: | :--- |
| Clean `VAL AP50` | 0.3839 | 0.3727（`ep16` 达 `0.3918`） | -0.0112 |
| **Degraded 相机退化 `VAL AP50`** | 0.2149 | **0.3051** | **+0.0902 (+42.0%)** |
| Degraded `oxford_pet` / `tsinghua_dogs` | 0.2477 / 0.2760 | **0.3403 / 0.3779** | 抗噪/抗模糊大幅提升 |
| `FLW test AP50` | 0.3980 | 0.3732 | — |

### 端到端眼部定位（`FLW test`，550 帧，归一化 `384×256`）

- 原始基线（全图单次级联）：均误 `40.74 px` / 中位 `30.84 px` / `p90 92.49 px` / `both≤5px 7.82%`
- **Gen2 零路由（`Gen2_wide_single_1x`）**：均误 `12.80 px` / 中位 `2.92 px` / `p90 38.26 px` / `both≤5px 59.45%` / `both≤10px 77.09%`
  - 50% 置信预算（实际覆盖 `46.9%`）：均误 `3.61 px` / `p90 6.11 px` / `both≤5px 79.84%` / `both≤10px 95.74%`
  - 30% 置信预算（实际覆盖 `28.2%`）：均误 `4.04 px` / `p90 5.58 px` / `both≤5px 84.52%` / `both≤10px 94.84%`
- 未见 `OpenImages V7` 硬负样本（1,000 张 `val/test`）：`mean_peak=-3.0`，`p90=-0.64`，`FPR@30%thr=0.1%`

## 已归档权重与机内文件

- **机内插件与遥测源码**：
  - `extensions/plugins/pet_af/head.c`：Gen2 `r11` 三级级联、`28% 3:2` ROI 裁剪、门控与 `pet_report_work()` 上报
  - `extensions/plugins/pet_af/pet_af_cascade_v2.h`：子像素 `3×3` soft-argmax 与眼距几何校验
  - `extensions/plugins/pet_af/body_v3_kd_weights.h`：`body_v3_kd` Q9 权重（8,036 参数）
  - `extensions/plugins/pet_af/head_v4_cam_kd_weights.h`：`head_v4_cam_kd` Q9 权重（8,036 参数，`r11` 使用）
  - `extensions/plugins/pet_af/head_v3_kd_weights.h`：`head_v3_kd` Q9 权重（8,036 参数，`r6`/`r9` 对照保留）
  - `extensions/plugins/pet_af/eye_w36b8_weights.h`：`eye_w36b8_shared` Q9 权重（14,402 参数）
  - `extensions/sdk/core/subject_af_peer.h` / `subject_af_peer.c`：`Z72_PET_WORK_TAG` 协议与 `[pet_af]` `dbg_*` 日志输出
- **归档权重**（`tools/pet_af/weights/`，含 `SHA256SUMS` 与 `FINAL_ACCEPTANCE.json`）：
  - `body_v3_kd/pet.pt` + `pet_body_cascade_v3_kd.bin`（`19,456 B`）
  - `head_v4_cam_kd/pet.pt` + `pet_head_cascade_v4_cam_kd.bin`（`19,456 B`）+ `network.json` + `summary.json`
  - `head_v3_kd/pet.pt` + `pet_head_cascade_v3_kd.bin`（`19,456 B`）
  - `eye_w36b8_shared/pet_eye.pt` + `pet_eye-q16.bin` + `network.json` + `pet_eye_w36b8_shared.bin`（`31,184 B`）

## 公开数据集来源与目录结构

| 数据集 / 源 | 适用模式 | 类别与标注 | 许可 / 条款 | 期望目录（相对于数据根目录） |
| --- | --- | --- | --- | --- |
| [Oxford-IIIT Pet](https://www.robots.ox.ac.uk/~vgg/data/pets/) | `body` / `head` | 猫 + 狗，37 品种。XML 提供紧致头部框，trimap（值 `1`）生成整身框 | CC BY-SA 4.0（原图版权归原作者） | `oxford-iiit-pet/images/*.jpg`、`annotations/{trainval,test}.txt`、`annotations/xmls/*.xml`、`annotations/trimaps/*.png` |
| [Stanford Dogs](http://vision.stanford.edu/aditya86/ImageNetDogs/) | `body` | 狗，120 品种，20,580 张，官方整身 XML 框 | ImageNet 条款（限非商业研究） | `stanford-dogs/Images/`、`Annotation/`、`train_list.mat`、`test_list.mat` |
| [Tsinghua Dogs](https://github.com/dejungle/Tsinghua-Dogs)（GitHub） | `body` / `head` | 狗，130 品种，70,428 张，XML 同时含 `bodybndbox` 与 `headbndbox` | 见仓库说明 | `tsinghua-dogs/{low-resolution,high-resolution}/`、`{low-annotations,high-annotations}/`、可选 `train.lst` / `validation.lst` |
| [COCO 2017](https://cocodataset.org/) | `body`（正样本+负样本） / `head`（仅负样本背景） | `cat` / `dog` 整身框，以及无猫狗真实背景用于 5% 误报门槛校准 | CC BY 4.0（标注） | `coco/annotations/instances_{train,val}2017.json`、`coco/{train,val}2017/*.jpg` |
| CatFLW / DogFLW | `eye` / `head`（蒸馏与眼部评测） | 猫狗关键点标注 | **CC BY-NC 4.0**（仅限非商业研究） | 仅用于离线训练/评测，仓库不分发原始图像 |
| [CAT Dataset](https://www.kaggle.com/datasets/crawford/cat-dataset) / [AnimalWeb](https://opendatalab.com/OpenDataLab/AnimalWeb/download) | `eye`（蒸馏教师与共享阶段） | 猫/犬科关键点扩充数据 | 见各自来源条款 | 仅用于离线训练，仓库不分发原始图像 |
| [Open Images V7](https://docs.voxel51.com/dataset_zoo/datasets/open_images_v7.html) | 硬负样本 | 无猫狗困难背景，用于压制误报 | 见来源条款 | 仅用于离线校准/评测 |

## 训练与回放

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

v0.42.0 原版头部 Q9 权重仍保留在 [head_weights.h](../../extensions/plugins/pet_af/head_weights.h) 供对照。实机计时和离线对比见 [增强动物识别](../../docs/enhanced-animal-detection.md)。原始试跑、级联实验和归档权重可从 [PR #28 的提交](https://github.com/JKWTCN/z7ii-extensions/tree/6070254205f48f8d97e5172b027ec75cd0886025/tools/pet_af) 查阅。
