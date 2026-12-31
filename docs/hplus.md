# H+ 提速 / H+ speed boost

## 中文

**H+ 提速**可提高 Z 7II 的 H+ 连拍速度。一个开关适用于所有快门类型：相机使用机械快门、电子前帘快门还是静音拍摄，就为哪一种提速。开关默认关闭。

| 快门 | 原厂 | 开启提速 |
| --- | ---: | ---: |
| 机械快门 | 10 张/秒 | 14 张/秒 |
| 电子前帘快门 | 10 张/秒 | 13 张/秒 |
| 静音拍摄 | 8 张/秒 | 13 张/秒 |

以上为 1/1000 秒、12 位 RAW 的速度。

<img src="images/hplus/h-plus-speed-boost-zh.png" alt="照片拍摄菜单中的「H+ 提速」和帮助页，简体中文与繁体中文" width="640">

菜单截图来自模拟器（QEMU）。

### 使用方法

1. 在**照片拍摄菜单**中开启 **H+ 提速**。
2. 选择 **H+** 释放模式和 **FX** 影像区域，尺寸选择**大**。
3. 画质选择 **RAW**（不含 JPEG），NEF 位深选择 **12 位**，AF 区域选择**单点**，也可使用手动对焦。快门速度使用 1/320 秒或更快。
4. 按住快门连拍，松开结束。关闭开关可恢复原厂连拍时序。

开关不会改变相机的其他设置。

### 适用条件

| 设置 | 机械快门和电子前帘快门 | 静音拍摄 |
| --- | --- | --- |
| 快门速度 | 1/320 秒或更快 | 不限，较慢时提速幅度较小 |
| 画质 | 仅 RAW | RAW 或 RAW + JPEG |
| NEF 位深 | 12 位 | 12 位或 14 位 |
| AF 区域 | 单点或手动对焦 | 不限，开启主体识别时提速幅度可能很小 |

不满足条件时保持原厂速度。DX、中或小尺寸、仅 JPEG 和视频不提速。使用机械快门或电子前帘快门时，闪光灯、包围、多重曝光和间隔拍摄也不提速。

- 缓冲将满时恢复原厂间隔，写满后速度取决于写卡。
- 机械快门和电子前帘快门每次连拍的第一个间隔为原厂的 100 ms。
- 静音拍摄逐行读出，灯光闪烁时画面可能出现横向条纹。

### 实拍结果

在 Z 7II 上使用带计时日志的测试版实拍，10 次连拍共 232 张，没有读出失败。以下为第 4 张起的平均速度，不含最后一张。

| 快门 | 设置 | 速度 |
| --- | --- | ---: |
| 机械快门 | 12 位 RAW，1/1000 秒 | 14.1 fps |
| 电子前帘快门 | 12 位 RAW，1/1000 秒 | 13.0 fps |
| 静音拍摄 | 12 位 RAW，1/1000 秒 | 13.4 fps |
| 静音拍摄 | 12 位 RAW + JPEG，1/1000 秒 | 13.5 fps |
| 静音拍摄 | 12 位 RAW，1/50 秒 | 10.8 fps |
| 静音拍摄 | 14 位 RAW，1/1000 秒 | 10.7 fps |
| 静音拍摄 | 14 位 RAW + JPEG，1/1000 秒 | 10.7 fps |

### 工作原理

相机有两个影像处理器。原厂顺序有时会让较慢的第二处理器连续处理两张照片。间隔缩短后，它可能来不及处理完，下一张的读出会停顿，照片也可能损坏。v0.48.0 的静音提速曾在实拍中因此损坏一张照片。现在提速时两个处理器轮流各处理一张。

静音拍摄使用带主体识别的宽区域 L 或自动区域时，只缩短拍摄请求间隔，仍沿用原厂的传感器时序和分配顺序。

设置保存在加载模块的卡上，文件为 `EXTENSIONS/HPLUS.CFG`，使用短目录名时为 `Z72EXT/HPLUS.CFG`。在 v0.48.0 中开启过「电子快门 H+ 提速」的，更新后此开关保持开启，并同时适用于机械快门和电子前帘快门。

如出现画面局部异常或拍后取景未恢复，请停止拍摄，等写卡灯熄灭后关机重启，关闭提速并保留相关照片。

## English

**H+ speed boost** makes H+ bursts on the Z 7II faster. One switch covers every shutter type: it speeds up whichever one the camera is using, whether mechanical, electronic front-curtain or silent. It is off by default.

| Shutter | Stock | With the boost |
| --- | ---: | ---: |
| Mechanical | 10 fps | 14 fps |
| Electronic front-curtain | 10 fps | 13 fps |
| Silent photography | 8 fps | 13 fps |

These speeds are for 1/1000 s and 12-bit RAW.

<img src="images/hplus/h-plus-speed-boost-en.png" alt="H+ speed boost in the Photo Shooting Menu and its help page" width="640">

The menu pictures come from an emulator (QEMU).

### How to use it

1. In the **Photo Shooting Menu**, turn on **H+ speed boost**.
2. Select **H+**, the **FX** image area and image size **Large**.
3. Choose **RAW** without JPEG, **12-bit** NEF recording and **Single-point AF** or manual focus. Use a shutter speed of 1/320 s or faster.
4. Hold the shutter-release button to shoot a burst. Release it to stop. Turn the switch off to restore stock timing.

The switch does not change any other camera setting.

### When it works

| Setting | Mechanical and front-curtain | Silent |
| --- | --- | --- |
| Shutter speed | 1/320 s or faster | Any, with less gain at slower speeds |
| Image quality | RAW only | RAW or RAW + JPEG |
| NEF bit depth | 12-bit | 12-bit or 14-bit |
| AF area | Single-point or manual focus | Any, but the gain may be small with subject detection |

Otherwise the camera keeps its stock speed. DX, image sizes Medium and Small, JPEG-only shooting and video are not boosted. With the mechanical and front-curtain shutter, neither are flash, bracketing, multiple exposure and interval timer shooting.

- Shortly before the buffer is full, the stock interval returns. After that, the card write speed sets the pace.
- With the mechanical and front-curtain shutter, the first interval of each burst is the stock 100 ms.
- Silent photography reads the picture line by line. Flickering lamps can leave horizontal bands.

### Results on a camera

A test build with a timing log was run on a Z 7II: ten bursts, 232 photos, no failed readouts. The speeds are averages from the fourth photo on, without the last one.

| Shutter | Settings | Speed |
| --- | --- | ---: |
| Mechanical | 12-bit RAW, 1/1000 s | 14.1 fps |
| Electronic front-curtain | 12-bit RAW, 1/1000 s | 13.0 fps |
| Silent | 12-bit RAW, 1/1000 s | 13.4 fps |
| Silent | 12-bit RAW + JPEG, 1/1000 s | 13.5 fps |
| Silent | 12-bit RAW, 1/50 s | 10.8 fps |
| Silent | 14-bit RAW, 1/1000 s | 10.7 fps |
| Silent | 14-bit RAW + JPEG, 1/1000 s | 10.7 fps |

### How it works

The camera has two image processors. The stock order sometimes gives the slower second one two photos in a row. At a shorter interval it may not finish in time. The next readout then stalls, and a photo can be damaged. The silent boost in v0.48.0 damaged a photo this way on a camera. With the boost on, the two processors now take turns.

In silent photography with subject detection in Wide-area AF (L) or Auto-area AF, only the interval between capture requests changes. The stock sensor timing and processor order remain.

The setting is stored on the card that loaded the module in `EXTENSIONS/HPLUS.CFG`, or `Z72EXT/HPLUS.CFG` on cards using short directory names. If **Electronic shutter H+ boost** was on in v0.48.0, this switch stays on after the update and also covers the mechanical and front-curtain shutter.

If part of an image looks corrupted or live view fails to return, stop shooting. Wait for the card access lamp to go out, restart the camera, turn the boost off and keep the affected photos.
