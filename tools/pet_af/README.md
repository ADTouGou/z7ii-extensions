# 猫狗（宠物）识别模型

模型用于从尼康 Z 7II 的 `384×256` 灰度取景帧中检测猫或狗，输出头部/眼部对焦点与框信息。当前定版为 **v0.43.0 的 Gen2 `r14b-clamp`**，将 **猫/狗双专精头部与眼部网络** 整合进单一 `pet_af` 从核插件（`extensions/plugins/pet_af/head.c`），在菜单中提供 **`OFF` / `Cat` / `Dog`** 三选一开关（`PETMODE.CFG` 保存 `0/1/2`），**零额外切换开销、零浮点、零 `libm`**，并包含完整的 **副处理器 → 主控 → `Z72DGxxx.LOG` Q9 遥测通道**。`r14b-clamp` 优化贴边/小尺寸猫狗头框的几何处理。

旧版开关保留在 `PETAF.CFG`。升级后请重新选猫或狗。最新设置位置和实机验收范围见[增强动物识别](../../docs/enhanced-animal-detection.md)。

## 机内定版架构（Gen2 `r14b-clamp`）

菜单选择物种后，主控通过 `mailbox->request.source_tick` 透传模式（`1 = Cat`、`2 = Dog`），**零 mailbox 布局改动**：

1. **Stage 1 — `body_v3_kd`（8,036 参数，通用）**：在完整 `384×256` 帧上粗检全身框，命中（`>= -760`）后外扩 **`+28%` 边距并强制等比 `3:2` 框**，裁剪放大回 `384×256` ROI。
2. **Stage 2 — 物种专精头部网络（各 8,036 参数，0 ms 额外耗时）**：
   - **`Cat (1)`**：`head_cat_kd`（修复原训练集 1 : 10.6 猫狗失衡后，`catflw` AP50 从 `0.3018 → 0.6189` **翻倍！**）
   - **`Dog (2)`**：`head_dog_kd`（`dogflw` AP50 `0.4988`，`tsinghua_dogs` AP50 `0.4902`）
3. **Stage 3 — 物种专精眼部网络（各 14,402 参数，36ch/8bk）**：仅在 `head_best >= -800` 时运行 `32×32` 子像素眼部热力图：
   - **`Cat (1)`**：`eye_w36b8_cat`（FLW `4.02 px / 70.10% both≤5px`）
   - **`Dog (2)`**：`eye_w36b8_dog`（FLW `5.71 px / 56.90% both≤5px`）

当前实机门控与几何校验（`head.c` & `pet_af_cascade_v2.h`）：

- `PET_BODY_DISPLAY_GATE_Q9 = -760`
- `PET_HEAD_DISPLAY_CAT_Q9 = -900`（`Z72DG012`/`013` 验证稳出 `applied = 33~37`）
- `PET_HEAD_DISPLAY_DOG_Q9 = -840`（`Z72DG016` 验证 `valid_heads` 从 `48.8% → 85.7%`，`applied` 从 `2 → 74`）
- `PET_EYE_STAGE_GATE_Q9 = -800`
- `PET_EYE_LOCK_TEST_Q9 = 200`（`Z72DG016` 中 `dbg_eye_max_q9` 已达 **`+613`**）
- `pet_eye_geometry_ok()`：`r14` 改为**对称眼距校验** `[0.08, 0.90] * anchor_side_px`，移除严格 `dx` 正负号限制，避免狗脸歪头或左右眼通道反转时误杀眼部锁定。
- `clamp_box()`（`pet.c`，`r14b-clamp`）：将贴合画幅边缘的头框按中心对称夹紧到 `[0..383] × [0..255]`，保证后续采样与写入不越界；最小头框边长从 `16×16` 放宽到 `12×12`，救回更小/更远的猫头；`supplement()` 在局部拷贝上夹紧，避免修改 `recent.box` 影响后续追踪。本次仅调整头框几何后处理，不改变权重、门控或眼部阈值。

## 副处理器遥测提取方法（`reply->work` → `Z72DGxxx.LOG`）

复用 64 字节共享 mailbox 中 `PET` 原本闲置的 **`reply->work`**（`Z72_PET_WORK_TAG = 0x32544550u`，定义于 `extensions/sdk/core/subject_af_peer.h`），零结构体扩张：

- `rows`：`[15:0]` = `int16_t body_q9`，`[31:16]` = `int16_t head_q9`（记录真实最高分，即使低于门控也上报）
- `assisted`：`[15:0]` = `int16_t eye_l_q9`，`[31:16]` = `int16_t eye_r_q9`
- `core_mask`：`bit0` `body_pass`、`bit1` `head_pass`、`bit2` `eye_ran`、`bit3` `eye_lock`、`bit4` `geom_ok`、`bit6..5` `state`
- `target`：`[15:0]` = `cx`，`[31:16]` = `cy`

主控 `extensions/sdk/core/subject_af_peer.c` 的 `pet_diag_record()` 聚合阶段计数、头部 Q9 直方图（`ge_m900` / `m840` / `m800` / `m720` / `m600`）与峰值快照，设定菜单底部 **Export log** 导出至 `EXTENSIONS/Z72DGxxx.LOG` 的 `[pet_af]` 段（`dbg_reports` 与 `slave_runs` 100% 一一对应，并输出 `mode=cat/dog/off`）。

## 实机 Z 7II 关键里程碑对比（`Z72DG001` ~ `Z72DG016.LOG`）

全部实机运行均 `peer_timeouts=0`、`exception: master=none, slave=none`。

| 轮次 | 配置 | `jobs_204` / 原厂命中 | `slave_runs` | `peer_hits` | `valid_heads`（有效率） | `confirmed` | **`applied`** | `dbg_eye_max_q9` | `slave_avg` / `max` |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 原版 `v0.42.0` | 单阶段 `head_weights.h` | — | 295 | 0 | 0 | 0 | 0 | — | 15.3 / 39.0 ms |
| `r6` (`Z72DG006`) | 通用 `head_v3_kd` (`-760/-840`) | 2,841 / 1,533 (54.0%) | 558 | 24 (4.3%) | 23 (95.8%) | 7 | 6 | — | 30.6 / 60.4 ms |
| `r11` (`Z72DG011`) | 通用 `head_v4_cam_kd` (`28%`, `-900`) | 1,882 / 769 (40.9%) | 459 | 21 (4.6%) | 21 (100.0%) | 4 | 3 | -1,313 | 29.8 / 57.7 ms |
| `r12` (`Z72DG012`) | **专精 `mode=cat`** (`-900`, 眼 `-720`) | 3,225 / 197 (6.1%) | 1,350 | 142 (10.5%) | 119 (83.8%) | 44 | **37** | **+71** | 30.2 / 57.6 ms |
| `r12b` (`Z72DG013`) | **专精 `mode=cat`** (`-900`, 眼 `-720`) | 3,433 / 100 (2.9%) | 1,559 | 144 (9.2%) | 91 (63.2%) | 33 | **33** | -246 | 29.8 / 60.2 ms |
| `r12b` (`014−013`) | 专精 `mode=dog` 增量 (`-900`, 眼 `-720`) | 1,328 / 61 (4.6%) | 566 | 43 (7.6%) | 21 (48.8%) | 6 | 2 | — | 29.9 ms |
| **`r13` (`Z72DG016`)** | **专精 `mode=dog` (`-840`, 眼 `-800`)** | 3,700 / 153 (4.1%) | 1,554 | **258 (16.6%)** | **221 (85.7%)** | **87** | **74** | **+613** | 33.3 / 60.3 ms |

> 拍宠物时建议关闭 `people_af`（人眼 AF）以避免从核争用。`r14` 修复了 `pet_eye_geometry_ok()` 的单向 `dx` 限制，待上机验证 `dbg_eye_lock` 首次点亮。`r14b-clamp` 仅调整头框夹紧与最小尺寸，不改变该验证状态。

## 离线猫/狗专精模型对比（8,036 参数，0 ms 额外耗时）

| 子集 | `r6` (`head_v3_kd`) | `r11` (`head_v4_cam_kd`) | **`head_cat_kd` / `head_dog_kd`** |
| :--- | ---: | ---: | ---: |
| 猫 `VAL AP50` (`oxford_pet cat`) | 0.1689 (0.3839) | 0.1728 (0.3686) | **0.3984 (0.5853)** |
| 猫 `TEST AP50` (`catflw`) | 0.0868 (0.3289) | 0.0761 (0.3018) | **0.3494 (0.6189)** |
| 狗 `VAL AP50` (`tsinghua` / `oxford`) | 0.3868 (0.4532 / 0.4476) | 0.3751 (0.4521 / 0.4034) | **0.4012 (0.4902 / 0.3919)** |
| 狗 `TEST AP50` (`dogflw`) | 0.1535 (0.4846) | 0.1473 (0.4627) | **0.1637 (0.4988)** |

## 已归档权重与机内文件

- **机内源码与权重头文件**（`extensions/plugins/pet_af/`）：
  - `pet.h` / `menu.c` / `pet.c`：英文三选一菜单 `Enhanced animal detection` → `OFF / Cat / Dog`（`STATUS_SLOT = 268u` 显示文本状态）、`PETMODE.CFG` (`0/1/2`)、`source_tick` 透传，以及 `r14b-clamp` 的头框夹紧/局部追踪拷贝
  - `head.c` / `pet_af_cascade_v2.h`：`r14` 双专精级联、对称眼距校验与 `pet_report_work()` 遥测（`r14b-clamp` 未修改）
  - `body_v3_kd_weights.h`、`head_cat_kd_weights.h`、`head_dog_kd_weights.h`、`eye_w36b8_cat_weights.h`、`eye_w36b8_dog_weights.h`（及对照保留的 `head_v3_kd_weights.h`、`head_v4_cam_kd_weights.h`、`eye_w36b8_weights.h`）
- **归档权重**（`tools/pet_af/weights/`，含 `SHA256SUMS`）：
  - `body_v3_kd/`、`head_cat_kd/`、`head_dog_kd/`、`eye_w36b8_cat/`、`eye_w36b8_dog/`、`head_v3_kd/`、`head_v4_cam_kd/`、`eye_w36b8_shared/`

## 数据集许可说明

- `Oxford-IIIT Pet`：`CC BY-SA 4.0`
- `COCO 2017`：`CC BY 4.0`（标注）
- `Stanford Dogs` / `Tsinghua Dogs` / `CAT Dataset` / `AnimalWeb` / `Open Images V7`：见各自来源条款
- `CatFLW` / `DogFLW`：**`CC BY-NC 4.0`**（仅限非商业研究；仓库不包含原始图像）
