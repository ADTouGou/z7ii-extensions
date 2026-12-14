# 增强人脸识别 / Enhanced face detection

在照片拍摄菜单底部选择「增强人脸识别」，使用原厂 ON/OFF 子菜单。首次使用时为 ON。保存后的选择随加载卡保留，配置文件名为 `PEOPLEAF.CFG`。FAT32 卡使用 `Z72EXT`，exFAT 卡使用 `EXTENSIONS`。 [配置目录](quick-start.md#配置目录)

在照片模式下选择 AF-S 或 AF-C，可使用「自动区域 AF（人物）」「宽区域 AF（L－人物）」，或将 C1／C2 的「主体识别」设为「人物」。宽区域补检只接受中心位于当前对焦区域内的候选。移动或调整区域后，扩展会丢弃旧区域的结果。

相机优先使用原厂结果。原厂没有给出脸框时，联合模型查找人头和人脸，优先采用可用的头框。主 E6 上的独立人眼模型保留原厂已有的眼框，只提交仍与当前画面匹配的近期结果。

- **侧脸或一只眼被遮挡**时，如果原厂给出一张脸且没有眼点，或扩展找到高置信度脸框，扩展可尝试补一只眼。它会把局部图像水平翻转再定位一次，两个结果的位置一致才提交单眼。
- **背影或只有头框**时，扩展仍要求双眼通过检查才补眼。低置信度的脸框也要通过双眼确认才能提交。取景时可能只显示人物框。

使用 `1.70-r5` 宿主时，将配套的 `Z72APP.BIN` 和 `Z72SLV.BIN` 放在同一张卡的根目录。副 E6 的两个核心按行分担联合模型的卷积计算，使用 ARM 整数双乘加指令 SMLAD。没有适配的副模块时，主 E6 在后台运行联合检测。

## 回放对比 / Replay comparison

以下比较 v0.35.0 与 v0.36.0 在相同样本上的离线结果。普通人像统计原厂识别和扩展补检合并后的候选，专项回放单独评估检测分支。两组数据都不能直接换算成实机合焦率。

| 同一批 256 张 USB 灰度人物图 | v0.35.0 | v0.36.0 | 变化 |
| --- | ---: | ---: | ---: |
| 有人脸框或人头框的图像 | 221 | 222 | +1 |
| 有至少一个眼框的图像 | 200 | 200 | 0 |
| 有两个眼框的图像 | 191 | 191 | 0 |
| 至少一只眼定位正确的图像 | 197 | 197 | 0 |
| 双眼都定位正确的图像 | 180 | 180 | 0 |
| 定位错误的眼框数 | 14 | 14 | 0 |

另测的 32 张背景裁块，两个版本均未出框。

### 困难场景专项回放 / Difficult scenes

| 人头检测 | 样本数 | v0.35.0 命中 | v0.36.0 命中 | 变化 |
| --- | ---: | ---: | ---: | ---: |
| 侧脸 | 528 | 65 | 52 | −13 |
| 疑似背影 | 151 | 24 | 13 | −11 |
| 遮挡人头 | 1,200 | 86 | 81 | −5 |
| 小人头（8–15 px） | 1,049 | 34 | 37 | +3 |
| 小人头（16–31 px） | 1,874 | 758 | 804 | +46 |

v0.36.0 的小人头命中增加，侧脸、疑似背影和遮挡组命中减少。表中只比较人头检测，未叠加原厂识别或人脸分支。部分样本也用于开发调优。

- 侧脸与疑似背影由 COCO 人体关键点筛选，朝向和头框为估计值。遮挡组使用 CrowdHuman 标注。三组均以指定目标为准，预测中心偏差小于参考框宽的 35%，宽度在参考框宽的 0.5 至 1.8 倍之间，且满足相机的候选尺寸限制，才计为命中。
- 小人头按 384×256 图像中最大有效标注框的短边分组。预测框宽须为 16–128 px、高须为 2–192 px，且与有效标注的交并比至少为 0.5。两组可提交的错框分别从 82 降至 73、从 193 降至 191。

**单眼补检**使用已裁好的 528 张单眼可见图像。原厂没有眼点时，v0.35.0 要求双眼同时通过，无法单独补一只眼。v0.36.0 在 33 张图中只提交了一只眼，其中 30 张位置正确，3 张位置错误。另有 4 张输出双眼，151 张疑似背影裁块中有 1 张误报。实际取景还需先取得符合条件的脸框。

## 运行日志 / Camera log

在设定菜单「自定义固件版本」下选择「导出日志」，查看 `[people_af]` 的 `model=portrait_focus_1`。保留原有字段名，`head_runs` 统计联合检测次数，`peer_hits` 统计副 E6 返回的有效候选，`head_frames` 和 `eye_frames` 分别统计实际补交人物框和眼框的帧数。`single_frames` 统计原厂没有眼点时扩展补交单眼的帧数。`slave_dual_runs` 统计双核共同计算次数，`local_runs` 统计主 E6 回退次数。`detect_avg_ms`、`detect_max_ms` 和 `eye_avg_ms`、`eye_max_ms` 分别记录联合检测和人眼定位的平均与最大耗时。人眼耗时包含按需执行的镜像复核。

## English

In the Photo Shooting Menu, open **Enhanced face detection** and choose ON or OFF. It starts ON on first use. The selection is saved to `PEOPLEAF.CFG` on the module card in `Z72EXT` for FAT32 or `EXTENSIONS` for exFAT. [Settings folder](quick-start.md#settings-folder)

In photo AF-S or AF-C, select **Auto-area AF (people)**, **Wide-area AF (L-people)**, or C1/C2 with **Subject detection** set to **People**. In wide-area modes, candidate centers must fall inside the active area. Moving or resizing the area discards results from the old area.

When the camera finds no face, a single model searches for both heads and faces, preferring a usable head box. The separate eye model on the main EXPEED 6 preserves existing stock eyes. With a single stock face lacking eye points or a high-confidence supplemental face, it can add one visible eye after confirming its location in a horizontally flipped crop. Head-only detections still require a pair to add eyes. Low-confidence faces require two eyes for acceptance.

On host `1.70-r5`, place matching `Z72APP.BIN` and `Z72SLV.BIN` files in the root of the same card. Both cores of the second EXPEED 6 share convolution rows using ARM SMLAD instructions. Without a compatible companion, the main processor runs the joint detector in the background.

On the same 256 USB grayscale images, v0.36.0 produced 222 frames with a head or face box, up from 221 in v0.35.0. Both versions correctly located at least one eye in 197 frames and both eyes in 180. Each produced 14 incorrect eye boxes and no boxes on 32 background crops.

In the [head detector comparison](#困难场景专项回放--difficult-scenes), hits increased from 34 to 37 of 1,049 images in the 8–15 px group and from 758 to 804 of 1,874 in the 16–31 px group. Hits fell from 65 to 52 of 528 profiles, 24 to 13 of 151 likely rear views and 86 to 81 of 1,200 occluded heads. COCO keypoints provided approximate poses and head locations. The comparison excludes stock detections and the face branch. Some samples informed tuning.

With no stock eye points, v0.35.0 required a pair. On 528 single-eye crops, v0.36.0 returned exactly one eye in 33 cases, 30 correct and 3 incorrect. These offline counts do not measure lens focus or tracking. On-camera timing for v0.36.0 remains unverified.

Use **Export log** below **Custom firmware version** in the Setup Menu. The `[people_af]` section identifies the model as `portrait_focus_1`. It reports dual-core participation, local fallback, timings and submitted candidates. `single_frames` counts frames where the extension supplied a single eye when no stock eye was present. Eye timings include mirror confirmation when used.

## 版本更新 / Version history

### v0.36.0

- 针对侧脸、背影、遮挡及小人头重新训练，增加可见单眼的镜像复核。
- Retrained for profiles, rear views, occlusion and small heads. A mirrored crop helps confirm a single visible eye.
- 人脸和人头改用联合模型，独立人眼模型在主 E6 上运行。修正人物识别回调位置，支持副 E6 双核推理，导出日志增加检测和眼点定位耗时。
- Combined face and head detection in one model, kept eye localization on the main EXPEED 6, corrected AF callback routing and added dual-core inference on the companion processor. Exported logs now include detection and eye localization times.

### v0.34.0

- 新增「宽区域 AF（L－人物）」和主体识别设为「人物」的 C1／C2 支持。移动或调整对焦区域后，丢弃旧区域的补检结果。
- Added support for Wide-area AF (L-people) and C1/C2 with People selected. Moving or resizing the focus area discards supplemental results from the previous area.

### v0.33.2

- 新增「增强人脸识别」，默认启用，可在人像自动区域 AF 中补充人头和眼睛候选。
- Added Enhanced face detection, enabled by default, to supplement head and eye candidates in Auto-area AF (people).
