# 猫狗（宠物）识别模型

模型用于从尼康 Z 7II 的 `384×256` 灰度取景帧中选出一只猫或狗，输出中心、宽、高和置信分数。模型直接沿用鸟类级联粗检网络 `Detector(False)` 的五通道输入、8 像素步长与 Q9 定点推理，导出的 `pet_weights.h` / `pet-q16.bin` 与现有 `bird_fixed_infer.h` 和副 EXPEED 6（`Z72SLV.BIN`）完全兼容。

支持两种**分开训练**的目标框模式（避免混用不同语义的标注框）：

- `--target body`（默认）：预测猫狗整身框，适合常规宠物跟踪与主体对焦。
- `--target head`：预测猫狗头部框，适合近距离人像/宠物头部对焦。

## 公开数据集来源与目录结构

所有数据集均需自行下载并解压到同一个数据根目录（`path/to/datasets`）。使用前请核对各数据集的使用条款。`pet_data.py` 默认使用 `--sources auto`，自动识别已存在的子目录。

| 数据集 / 源 | 适用模式 | 类别与标注 | 许可 / 条款 | 期望目录（相对于数据根目录） |
| --- | --- | --- | --- | --- |
| [Oxford-IIIT Pet](https://www.robots.ox.ac.uk/~vgg/data/pets/) | `body` / `head` | 猫 + 狗，37 品种。XML 提供紧致头部框，trimap（值 `1`）生成整身框 | CC BY-SA 4.0（原图版权归原作者） | `oxford-iiit-pet/images/*.jpg`、`annotations/{trainval,test}.txt`、`annotations/xmls/*.xml`、`annotations/trimaps/*.png` |
| [Stanford Dogs](http://vision.stanford.edu/aditya86/ImageNetDogs/) | `body` | 狗，120 品种，20,580 张，官方整身 XML 框 | ImageNet 条款（限非商业研究） | `stanford-dogs/Images/`、`Annotation/`、`train_list.mat`、`test_list.mat` |
| [Tsinghua Dogs](https://github.com/dejungle/Tsinghua-Dogs)（GitHub） | `body` / `head` | 狗，130 品种，70,428 张，XML 同时含 `bodybndbox` 与 `headbndbox` | 见仓库说明 | `tsinghua-dogs/{low-resolution,high-resolution}/`、`{low-annotations,high-annotations}/`、可选 `train.lst` / `validation.lst` |
| [COCO 2017](https://cocodataset.org/) | `body`（正样本+负样本） / `head`（仅负样本背景） | `cat` / `dog` 整身框，以及无猫狗真实背景用于 5% 误报门槛校准 | CC BY 4.0（标注） | `coco/annotations/instances_{train,val}2017.json`、`coco/{train,val}2017/*.jpg` |

> 划分规则：Oxford-IIIT Pet 保留官方 `test.txt` 为测试集，`trainval.txt` 按文件名哈希划分 20% 为验证集；Stanford Dogs 保留官方 `test_list.mat` 为测试集，`train_list.mat` 划分 15% 为验证集；Tsinghua Dogs 保留官方 `validation.lst` 并在无独立测试集时对半划分为验证/测试；COCO 2017 的 `val2017` 按 `image_id` 奇偶划分为验证/测试。

## 训练与回放

在仓库根目录运行。需要 Python 3.12、PyTorch、NumPy、OpenCV、SciPy（读取 Stanford Dogs `.mat`）、LLVM Clang，以及可选的 Unicorn（`--arm-parity` 仿真验证）。

```powershell
$python = 'python'
$dataset = 'path/to/datasets'
$run = 'artifacts/pet-af-body'

# 1) 生成固定点特征与框标签 cache（可选 --target head 或 --sources oxford_pet coco）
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

## 输出文件

- `pet.pt`：`tools/bird_cascade/model.py` 中 `Detector(False)` 的 PyTorch 权重。前五个输出通道依次为分数 logit、中心横纵偏移 logit、框宽高对数。
- `pet_weights.h`：定点权重、每层移位和 `PET_GATE_Q9`（在验证集无宠物负样本误报率 ≤ 5% 约束下优化单候选框 F1）。`pet-q16.bin` 为按层顺序存放的二进制权重与偏置，`network.json` 记录参数量、MACs 与校验值。
- `pet_replay.dll` / `pet_replay.so`：`pet_replay_frame` 接收连续 `384×256` 灰度字节和长度为 5 的 `int32_t` 数组，输出 `[score_q9, x, y, width, height]`；`z72_main` 用于 `tools/module.py` + Unicorn 的 Cortex-A7 逐位一致性校验。
- `metrics.json`：按来源和目标框尺寸统计浮点和定点单候选 AP50、框召回率、中心命中率与负样本误报率。

当前分支提供离线训练、导出和回放框架。`body` 模式已在 Oxford-IIIT Pet、Stanford Dogs 与 COCO 2017 上完成首次正式离线试跑（24 epochs）；随后完成了 `head` 预实验、独立的猫狗双眼关键点模型，以及把它们串联起来的 ROI 级联重训（body → head → eye）。结果、数据划分、限制与复现命令见 [猫狗识别离线试跑报告](RESULTS.md)。这些模型均尚未集成到机内菜单，也未在 Z 7II 真机上验证耗时与连续对焦效果。

报告实际使用的 6 组训练权重已随仓库保存在 [`tools/pet_af/weights/`](weights/)，包括初期 `baseline` 的 body/head/eye、最终 `cascade` 的微调 body、ROI head 和稳健眼模型；带校验和的文件清单、用途及直接评测命令见 [权重说明](weights/README.md)。初始与最终眼模型、初始 body/head 同时提供 PyTorch checkpoint 与已导出的 Q9 `pet_weights.h` / `pet-q16.bin`；最终微调的 body 和 ROI head 是闭环离线评测实际使用的 `.pt`，没有把它们声称为已验证的机内导出件。数据集、cache 和训练中间产物仍不提交。

## 双眼关键点预实验（CatFLW / DogFLW）

`head`/`body` 框检测器回答“头或身体在哪里”，最初的眼模型只回答“在给定的头脸裁剪里，两只眼睛在哪里”。最初两者**没有串联**：训练/评测时从 FLW 标注框生成裁剪。下文追加的 ROI 级联已用检测器预测框做闭环评估，但仍没有把关键点接入机内 AF。

- `train_eye.py`：从 384×256 归一化灰度帧的标注框中心取 32×32 方形裁剪（不足 20 或超过 240 时截断），输出左右眼各一张 16×16 热图；`prepare` 生成固定点 cache，`fit` 训练、选最佳 QAT 权重并导出 `pet_eye.pt`、`pet_eye_weights.h`、`pet_eye-q16.bin`、`network.json`、`metrics.json`。
- `eye_replay.c` 与 `verify_eye.py`：独立的 Q9 x64 回放及可选 Cortex-A7 Unicorn 一致性检查；它只是离线验证参考，不是相机菜单或主机固件入口。
- 当前提交的默认结构是 24 特征通道、6 个深度可分离残差块，共 5,522 参数、1,253,376 MACs；QAT 后 512 个 int16 Q9 输出的 payload 为 11,144 字节。
- 数据仅用于非商业研究：CatFLW、DogFLW 图片未随仓库分发，训练/验证/测试划分和排除的异常标注见报告。仓库只随附研究复现所需的实验权重供审阅，不构成对 FLW 数据、衍生权重商业使用或再分发的授权；不要把这些权重当作可自由再分发的数据集。

可从仓库根目录复现最终配置（需要 Python 3.12、PyTorch、NumPy、OpenCV 和 PATH 中的 LLVM Clang；ARM 校验另需 Unicorn）：

```powershell
$python = 'python'
$datasets = 'path/to/datasets'
$run = 'artifacts/pet-af-eye-v1'

# FLW 根目录下应有 CatFLW/{images,labels} 与 DogFLW/{train,test}/{images,labels}。
& $python -B tools/pet_af/train_eye.py prepare "$datasets/flw/CatFLW" "$datasets/flw/DogFLW" "$run/cache"

# fit 目录需同时含 cache 的 npz，训练/导出产物也写入该目录。
$work = "$run/exp-w24"
New-Item -ItemType Directory -Force $work | Out-Null
Copy-Item "$run/cache/*.npz" $work
Copy-Item "$run/cache/dataset.json" $work
& $python -B tools/pet_af/train_eye.py fit $work --epochs 40 --qat-epochs 6 --batch-size 128

# 编译同一组 Q9 权重供 x64 与 Unicorn 回放（Windows x64 示例）。
& clang -std=c11 -O3 -shared -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -fuse-ld=lld '-Wl,/noentry' '-Wl,/nodefaultlib' -I extensions/plugins/bird_af -I $work tools/pet_af/eye_replay.c -o "$work/eye_replay.dll"
& $python -B tools/pet_af/verify_eye.py $work $work --samples 12 --arm
```

报告中的误差以归一化 `384×256` 帧的像素计，只是离线 landmark 定位误差，不是相机对焦精度。实际部署前还需要可靠的头部框、更多物种/姿态/光照数据以及置信度门控与真机推理性能验证；详见报告的“优化方向”。

## ROI 级联重训（body → head → eye）

旧链把整帧分别交给 body、head 和 eye，头框误差会直接放大眼点误差。本轮从旧权重继续，不改推理主逻辑：微调 body；用微调后的 body 提议裁出放大 ROI，再从零训练 ROI head；把真实预测的头框和随机偏移共同用于眼睛训练；最后在同一组 FLW calibration/test 上比较旧全帧链与新级联。FLW 仅作离线研究，图片和 cache 仍不提交。本轮实际使用的 `cascade/{body,head,eye}/pet*.pt` 以及稳健眼的 Q9 导出件已保存在 [`weights/cascade/`](weights/cascade/)，初始链权重在 [`weights/baseline/`](weights/baseline/)；它们的校验和与形态见 [权重说明](weights/README.md)。

- `cascade.py`：body 提议 → 外扩 8% 重采样 ROI → head → 由头框中心/边长取 32×32 eye 裁剪。`head-cache` 生成 ROI head cache，过滤掉被 ROI 边界截去超过 45% 的头框。
- `eye_robust.py`：保留 5,199 个原始 GT-anchor 训练样本，追加 5,199 个实际预测头框 anchor 与 10,398 个确定性抖动样本；不修改 calibration/test。
- `train.py`：沿用原检测器；本轮 `body-tuned` 微调 12 epochs，`head-tuned` 训练 32 epochs，各自按验证集选择权重。
- `train_eye.py`：沿用 24 通道 / 6 blocks / 5,522 参数的双眼模型，从旧 w24 权重以 16 epochs 浮点 + 4 epochs QAT 微调；只按 calibration 平均眼误差选 QAT 权重。
- `cascade_eval.py`：在 FLW calibration（540 帧）与 test（550 帧）保存旧链、新链及消融的逐帧预测。`cascade_report.py`：只用 calibration 选择平均眼置信度阈值，在 test 报告冻结阈值的覆盖率/误差，并生成样例叠图。

可从仓库根目录完整重训复现（`$datasets` 布局同前；`$run` 指向 ignored 的产物目录，训练产生的 checkpoint 与中间产物仍写入此处；想直接用已经训练好的权重做离线评测，见 [权重说明](weights/README.md#直接用于已训练模型的评测)）：

```powershell
$run = 'artifacts/pet-af-cascade-v1'
& $python -B tools/pet_af/train.py artifacts/pet-af-body-v1/cache "$run/body-tuned" --epochs 12 --weights artifacts/pet-af-body-v1/base/pet.pt --threads 16
& $python -B tools/pet_af/cascade.py head-cache $datasets artifacts/pet-af-head-v1/cache "$run/body-tuned/pet.pt" "$run/head-cache" --workers 16
& $python -B tools/pet_af/train.py "$run/head-cache" "$run/head-tuned" --epochs 32 --threads 16
& $python -B tools/pet_af/eye_robust.py prepare $datasets artifacts/pet-af-eye-v1/exp-w24 "$run/eye-robust" "$run/body-tuned/pet.pt" "$run/head-tuned/pet.pt"
& $python -B tools/pet_af/train_eye.py fit "$run/eye-robust" --initial artifacts/pet-af-eye-v1/exp-w24/pet_eye.pt --epochs 16 --qat-epochs 4 --batch-size 256 --threads 16
& $python -B tools/pet_af/cascade_eval.py $datasets "$run/eval" --old-body artifacts/pet-af-body-v1/base/pet.pt --old-head artifacts/pet-af-head-v1/base/pet.pt --old-eye artifacts/pet-af-eye-v1/exp-w24/pet_eye.pt --body "$run/body-tuned/pet.pt" --head "$run/head-tuned/pet.pt" --eye "tuned_eye=$run/eye-robust/pet_eye.pt"
& $python -B tools/pet_af/cascade_report.py "$run/eval" --dataset $datasets
```

眼睛 Q9 参考库的编译与校验命令同上，把 `$work` 换成 `$run/eye-robust`。`cascade_report.py` 默认生成 `eval/operating_points.json` 与 `eval/test_examples.png`。上面的训练脚本以 `artifacts/...` 工作路径为起点；随仓库的 [`weights/`](weights/) 是同一批实际权重的只读归档，直接评测时替换相应 `--body`、`--head`、`--eye`、`--old-*` 输入即可，不要对归档目录运行会写入 DLL 或交换文件的训练/导出命令。

**结果与边界。** ROI head 的 Oxford 验证 top1 AP50 从 24.90% 提至 34.89%；给定 GT 锚点下 Q9 眼模型 test 平均误差从 10.23 降至 9.36 px，双眼同时 ≤5 px 从 162/550 提至 170/550。旧全帧链 → 新级联（不门控）的 FLW test 平均误差从 40.74 → 33.17 px、中位 30.84 → 12.34 px，但 P90 仍为 90.68 px，双眼同时 ≤5 px 仅 95/550（17.27%），长尾不合格。平均双眼热图峰值 logit 是有效的弃权信号：用 calibration 前 30% 预算选出的阈值，test 覆盖 150/550（27.27%），平均误差 8.74 px、中位 4.19 px、双眼同时 ≤5 px 45.33%；覆盖仍只有约四分之一，不能当成全帧可用的成绩。注意 P90/P95 与“双眼同时命中”针对归一化 384×256 坐标，不是相机最终对焦精度。详细数值、Q9/ARM 回放和后续优化方向见 [报告](RESULTS.md) 新增的 ROI 级联章节；推荐把眼睛置信度作为**弃权/重检门**而非直接用旧严格检测门限拒绝九成帧。
