# H+ 提速 / H+ boost

## 中文

照片拍摄菜单有两个独立的开关，默认都关闭。静音拍摄时使用[电子快门 H+ 提速](#电子快门-h-提速)，关闭静音拍摄时使用[机械快门 H+ 提速](#机械快门-h-提速)。

### 电子快门 H+ 提速

从 v0.48.0 起，Z 7II 可在静音拍摄时提高 H+ 连拍速度。开关默认关闭。

1. 在**照片拍摄菜单**中开启**静音拍摄**和**电子快门 H+ 提速**。
2. 选择 **H+** 释放模式、**FX** 影像区域和**大尺寸**。画质选择 **RAW** 或 **RAW + JPEG**，NEF 可用 12 位或 14 位。
3. 按住机身快门连拍，松开结束。选择 **OFF** 可恢复原厂连拍时序。开关不会替你改变画质、释放模式或快门速度。

#### 速度与限制

下表是 Z 7II 机身快门实拍结果。两次拍摄均使用 RAW + JPEG Fine、1/50 秒、f/4、ISO 400 和 AF-C 单点。旧版在此画质下未触发提速，作为参考。按首末照片的拍摄时间差计算平均帧率，NEF 和 JPEG 合计为一次曝光。

| NEF 位深 | 旧版参考 | 开启提速 | 本次张数 | 第 8 张至末张 |
| --- | ---: | ---: | ---: | ---: |
| 12 位 | 7.06 fps | 10.67 fps | 44 | 10.78 fps |
| 14 位 | 5.86 fps | 8.87 fps | 38 | 8.90 fps |

扩展没有前 8 张的限制。实际速度和连续张数取决于曝光、对焦、机身连拍上限、缓冲和写卡速度。宽区域 L 或自动区域开启主体识别时，包括使用这些区域的扩展模式，只缩短拍摄请求间隔，保留原厂传感器和图像传输时序，提速幅度可能很小。此开关不适用于仅 JPEG、机械快门和视频。

设置保存在加载模块的卡上，文件为 `EXTENSIONS/HPLUS.CFG`，使用短目录名时为 `Z72EXT/HPLUS.CFG`。如出现画面局部异常或拍后取景未恢复，请停止拍摄，等写卡灯熄灭后关机重启，关闭提速并保留相关照片。

### 机械快门 H+ 提速

> 完整版尚未在相机上测试。下面的速度来自较早的测试模块，缓冲和首个间隔的说明来自代码与模拟测试。

开启后，机械快门 H+ 连拍从原厂的 10 张/秒提高到约 14 张/秒。测试模块在 Z 7II 上以 1/1000 秒实拍，缓冲写满前平均 14.05 fps。

使用电子前帘快门时提高到约 13 张/秒。这时相机要等上一张读出完成后才能准备好下一张，测试模块在 1/1000 秒下最高约 13.3 fps，请求更短的间隔也不会更快，节奏反而不均匀；请求 78 ms 时节奏均匀。因此间隔设为 77 ms，该数值本身尚未上机。

<img src="images/hplus/mechanical-shutter-menu-zh.png" alt="照片拍摄菜单中的「机械快门 H+ 提速」和帮助页，简体中文与繁体中文" width="640">

菜单截图来自模拟器（QEMU）。

1. 在**照片拍摄菜单**中关闭**静音拍摄**，开启**机械快门 H+ 提速**。
2. 在**自定义设定菜单**中将**快门类型**设为**机械快门**、**电子前帘快门**或**自动**，快门速度使用 1/320 秒或更快。
3. 选择 **H+** 释放模式和 **FX** 影像区域。画质选择 **RAW**（不含 JPEG），尺寸选择**大**，NEF 位深选择 **12 位**。AF 区域选择**单点**，也可使用手动对焦。
4. 按住快门连拍，松开结束。选择**禁用**可恢复原厂连拍时序。

- 使用 XQD 卡时，预计可全速连续拍摄约 40 张。缓冲将满时恢复原厂的 100 ms 间隔，写满后速度取决于写卡。
- 每次连拍的第一个间隔也是 100 ms。
- 其他设置保持原厂速度，包括慢于 1/320 秒的快门速度、RAW + JPEG、14 位、其他 AF 区域、主体识别、DX、闪光灯、包围、多重曝光和间隔拍摄。

相机有两个影像处理器。原厂顺序每七张会让副处理器连续处理两张，而它处理一张 12 位照片约需 78 ms。间隔缩短到 78 ms 以下时，下一张的读出会停顿约 0.3 秒，照片也可能损坏。开启提速后，两个处理器轮流各处理一张。

设置保存在 `EXTENSIONS/HPLUSM.CFG`，使用短目录名时为 `Z72EXT/HPLUSM.CFG`。如照片出现局部异常，请停止拍摄，关闭提速并保留相关照片。

## English

The Photo Shooting Menu has two separate switches. Both are off by default. [Electronic shutter H+ boost](#electronic-shutter-h-boost) works with silent photography on, [Mechanical shutter H+ boost](#mechanical-shutter-h-boost) with silent photography off.

### Electronic shutter H+ boost

Starting with v0.48.0, the Z 7II can shoot faster bursts in H+ during silent photography. The boost is off by default.

1. In the **Photo Shooting Menu**, turn on **Silent photography** and **Electronic shutter H+ boost**.
2. Select **H+**, the **FX** image area and **Large** image size. Choose **RAW** or **RAW + JPEG** with 12-bit or 14-bit NEF recording.
3. Hold the camera's shutter-release button to shoot a burst. Release it to stop. Select **OFF** to restore stock timing. The switch leaves image quality, release mode and shutter speed unchanged.

#### Speed and limitations

These Z 7II bursts used the camera's shutter-release button, RAW + JPEG Fine, 1/50 s, f/4, ISO 400 and single-point AF-C. The earlier build did not apply the boost at this image quality. The averages use the time between the first and last exposures, counting each NEF and JPEG pair once.

| NEF depth | Earlier build | Boost on | Shots with boost | Shot 8 to last |
| --- | ---: | ---: | ---: | ---: |
| 12-bit | 7.06 fps | 10.67 fps | 44 | 10.78 fps |
| 14-bit | 5.86 fps | 8.87 fps | 38 | 8.90 fps |

The boost can continue beyond eight shots. Exposure, focus, the camera's burst limit, buffer capacity and card write speed affect burst speed and length. With subject detection in Wide-area AF (L), Auto-area AF or extensions based on these modes, only the interval between capture requests changes. The camera retains stock sensor and image transfer timing, so gains may be small. This switch does not affect JPEG-only shooting, the mechanical shutter or video.

The setting is stored on the card that loaded the module in `EXTENSIONS/HPLUS.CFG` or `Z72EXT/HPLUS.CFG` on cards using short directory names. If part of an image looks corrupted or live view fails to return, stop shooting. Wait for the card access lamp to go out, restart the camera, turn the boost off and keep the affected photos.

### Mechanical shutter H+ boost

> The full build has not been tested on a camera yet. The speed below comes from an earlier test module. The notes on the buffer and the first interval come from the code and simulation.

This raises H+ with the mechanical shutter from the stock 10 fps to about 14 fps. A test module on a Z 7II averaged 14.05 fps at 1/1000 s until the buffer was full.

With the electronic front-curtain shutter it goes to about 13 fps. In this mode the camera is only ready for the next photo some time after the last one has been read out. A test module reached at most about 13.3 fps at 1/1000 s, and asking for shorter intervals did not make it faster, only less even. At 78 ms the pace was even. The interval is therefore set to 77 ms. That exact value has not been run on a camera yet.

<img src="images/hplus/mechanical-shutter-menu-en.png" alt="Mechanical shutter H+ boost in the Photo Shooting Menu and its help page" width="640">

The menu pictures come from an emulator (QEMU).

1. In the **Photo Shooting Menu**, turn **Silent photography** off and **Mechanical shutter H+ boost** on.
2. In the **Custom Settings Menu**, set **Shutter type** to **Mechanical shutter**, **Electronic front-curtain shutter** or **Auto**. Use a shutter speed of 1/320 s or faster.
3. Select **H+** and the **FX** image area. Choose **RAW** without JPEG, image size **Large** and **12-bit** NEF recording. Use **Single-point AF** or manual focus.
4. Hold the shutter-release button to shoot a burst. Release it to stop. Select **Disable** to restore stock timing.

- With an XQD card, expect about 40 shots in a row at full speed. Shortly before the buffer is full, the interval returns to the stock 100 ms. After that, the card write speed sets the pace.
- The first interval of each burst is 100 ms too.
- All other settings keep the stock speed. This includes shutter speeds slower than 1/320 s, RAW + JPEG, 14-bit, other AF areas, subject detection, DX, flash, bracketing, multiple exposure and interval timer shooting.

The camera has two image processors. In the stock order, the second one gets two shots in a row in every seven, and it needs about 78 ms for a 12-bit shot. At a shorter interval, the next readout stalls for about 0.3 s and the photo can be damaged. With the boost on, the two processors take turns.

The setting is stored in `EXTENSIONS/HPLUSM.CFG` or `Z72EXT/HPLUSM.CFG`. If part of an image looks corrupted, stop shooting, turn the boost off and keep the affected photos.
