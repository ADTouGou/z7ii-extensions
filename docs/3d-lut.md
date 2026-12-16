# 照片 3D LUT / Photo 3D LUTs

简体中文 | [English](#english)

v0.38.0 首次为 Z 7II 加入照片 3D LUT 支持。可在照片 i 菜单的「设定优化校准」中选择 L01–L16。选中 L 槽后，相机自动以「标准」为基础处理照片。切回原厂「标准」即可关闭 LUT，方便对照。

## 转换和安装

1. 在「设定菜单 → 自定义固件版本」确认宿主为 `1.70-r5`。按[快速开始](quick-start.md)安装同一版本的主、副模块。
2. 在 Windows x64 打开 [cube-to-lut.exe](../releases/cube-to-lut.exe)，选择 2–65 阶 SDR 3D `.cube`。建议使用适合标准 sRGB 照片的配方。输出名用 1–19 个英文字母、数字、空格、短横线或下划线。
3. 选择强度并点击「生成 .LUT + .Y3D」。将两个文件一起复制到实际加载模块的卡，目录如下。可放多组，按文件名排序，最多显示 16 组。
4. 完整关机再开机，进入照片 i 菜单，浏览并确认 L 槽。首次选择和切换配方需要读取约 5.13 MiB 的表，请等待加载完成。

```text
/
├── Z72APP.BIN
├── Z72SLV.BIN
└── LUT/
    ├── WARM.LUT
    ├── WARM.Y3D
    ├── COOL.LUT
    └── COOL.Y3D
```

## 拍摄时的提示

按下快门后，后屏中央会在 JPEG 套色期间显示「正在应用 3D LUT...」。查表完成后提示自动消失，无需按 OK。此时相机可能仍在编码或写卡，取卡前请等存储卡访问指示灯熄灭。

![Z 7II 拍摄后在取景画面中央显示「正在应用 3D LUT...」](images/3d-lut/applying.png)

## 全尺寸 JPEG 套色耗时

Z 7II 在 `1.70-r5` 宿主上使用双 EXPEED 6、L01 配方拍摄 FX 格式 JPEG L（8256 × 5504），两次记录的套色总耗时均约为 **1.4 秒**。下表来自 R16 开发版的实机日志，仅记录了这组单拍中的第 1 张和第 4 张。

| 拍摄顺序 | 主图套色 | 套色总耗时 |
| --- | ---: | ---: |
| 第 1 张 | 1.269 秒 | 1.405 秒 |
| 第 4 张 | 1.274 秒 | 1.387 秒 |

总耗时包括处理前的初始化、主图和内嵌预览图套色，不含后续 JPEG 编码和写卡。两张照片的主图均有 5504 行通过双通道 DMA 写回。实际耗时会随照片尺寸、画面内容和处理器负载变化。

## 预览和成片

- `.LUT` 是按「标准」sRGB 校准的 ISP 取景近似。强烈的局部色相变化可能与成片不同。无需逐个拍色卡。
- `.Y3D` 保存 256³ 个 8 位 YCbCr 输入对应的结果。双 EXPEED 6 在静态 JPEG 编码前分块查表。无损压缩针对已量化的查表数据，JPEG 编码本身仍有损。高分辨率照片需要额外处理时间。
- 该功能面向照片 JPEG，拍摄 RAW + JPEG 时请用 JPEG 对照。不会把 LUT 烘焙进 NEF 原始像素，也不用于视频。
- 选择记录保存在加载卡的 `EXTENSIONS/COLORDEV.CFG` 和 `EXTENSIONS/LUT3D.CFG`。[NP3 的 B 槽](flexible-color.md)继续使用 `CUSTOMPC/`，L 槽只扫描根目录下的 `LUT/`。

## 遇到问题

- 看不到 L 槽时，请检查宿主版本和配套的主、副模块，并确认加载卡根目录的 `LUT/` 文件夹中同时有同名的 `.LUT` 和 `.Y3D` 文件。
- 确认后退回原选择时，等相机处理完成再试。两个文件必须来自同一次转换，混搭或损坏会导致校验失败。
- 若转换器提示差分字典已满，请降低强度再试或更换配方。已有文件会保留，请用新名字导出。[转换器源码及构建](../tools/cube_to_lut/README.md)

## 技术实现与致谢

感谢 [Wonder Lantern Z30](https://github.com/WonderLantern/wonder-lantern-z30) 的开发者和参与实测的社区成员。以下研究帮助我们确定了 Z 7II 的处理方式。

- **取景与直出**。我们参考了 Z30 的 [Direct-ISP 和 64 MiB 预展开查表方案](https://github.com/WonderLantern/wonder-lantern-z30/blob/c347ad5acc3755b210b30b2067a0dbfc4fdee95f/README.md#L72)。Z 7II 从同一份 Cube 生成两份数据，取景时用 ISP 近似预览，拍照时在 JPEG 编码前执行完整的 256³ 查表。
- **分块查表**。我们沿用了 Z30 的 [128 × 8 像素分块方式](https://github.com/WonderLantern/wonder-lantern-z30/commit/7bfa428429871ae38fefdc82116c561d746ddf41)，让相邻行的像素尽量复用缓存。处理 NV16 格式的亮度和色度数据时，也参考了 [Issue #82 中关于 ARM 指令和访存开销的讨论](https://github.com/WonderLantern/wonder-lantern-z30/issues/82)。
- **原地处理实验**。我们参考 Z30 的 [WBWA 缓存别名研究](https://github.com/WonderLantern/wonder-lantern-z30/blob/c347ad5acc3755b210b30b2067a0dbfc4fdee95f/src/z30_extensions/features/photo/pipeline.py#L260-L349)，测试过通过另一个可缓存地址直接处理同一块图像内存。v0.38.0 保留相机原有的内存映射，不创建临时缓存别名。

### 针对 Z 7II 的性能优化

- **压缩查表**。[转换器](../tools/cube_to_lut/src/fit.rs)将每组固定色度下的 32 个连续亮度样本编码为一个基准值和三个差分字典索引。按每项 4 字节存储的 256³ 表需要 64 MiB，压缩后的表数据为 5.125 MiB。相机[预先展开中性色附近的常用数据](../extensions/plugins/live_lut/full_pixels.h)，其余颜色用 ARM `UADD8` 指令并行还原各通道，无需逐像素插值。
- **双 EXPEED 6 四核协作**。[副 E6 的 JPEG 任务](../extensions/plugins/live_lut/still_jpeg.c)按空闲情况把图像分块交给本地辅助核和[主 E6 的两个工作任务](../extensions/plugins/live_lut/full_master.c)。辅助核使用双缓冲，处理当前块时可以排入下一块。只有 JPEG 任务负责将结果写回原图。
- **双通道 DMA**。图像布局允许且有两个空闲通道时，[DMA](../extensions/plugins/live_lut/jpeg_dma.h)分别搬运亮度和色度平面。CPU 在一个平面传输期间同步另一个平面的缓存，减少等待。只有一个通道时由 CPU 搬运另一平面，无可用通道时由 CPU 完成复制。

## English

Version 0.38.0 introduces photo 3D LUTs for the Z 7II. On host `1.70-r5`, install matching `Z72APP.BIN` and `Z72SLV.BIN` files from v0.38.0 or later on the same card. See [Quick Start](quick-start.md#english) and the directory example above.

1. Open the [Windows x64 converter](../releases/cube-to-lut.exe) and select an SDR 3D Cube of size 2–65 suitable for Standard sRGB photos. Use 1–19 ASCII letters, digits, spaces, hyphens or underscores for the name.
2. Choose strength, then click **生成 .LUT + .Y3D**. Copy both files to `LUT/` at the root of the card that loads the module. Power-cycle the camera.
3. Open **Photo i → Set Picture Control** and confirm L01–L16. Pairs are sorted by filename. Allow time to load about 5.13 MiB when switching. L slots use Standard as their base. Select Nikon Standard to turn the LUT off.

After you take a photo, **Applying 3D LUT...** appears in the center of the display while the camera applies the lookup to the JPEG. The message clears automatically. Encoding and writing may continue, so wait for the card access lamp to go out before removing the card. [View the camera screenshot](images/3d-lut/applying.png).

The ISP preview uses the calibrated `.LUT` approximation. Strong color changes may look different in the final JPEG. The two EXPEED 6 processors use the `.Y3D` lookup for all 256³ 8-bit YCbCr inputs before JPEG encoding. The quantized table is compressed losslessly. JPEG encoding remains lossy. Processing takes extra time. NEF sensor data and video are unaffected.

### Full-resolution JPEG processing time

Applying the LUT took **about 1.4 seconds** in two recorded shots on a Z 7II with host `1.70-r5`, both EXPEED 6 processors, and L01 selected. The R16 development build logged shots 1 and 4 of a single-frame sequence at FX JPEG Large (8256 × 5504).

| Shot | Main image | Total LUT processing |
| --- | ---: | ---: |
| 1 | 1.269 s | 1.405 s |
| 4 | 1.274 s | 1.387 s |

The total includes setup, the main image and embedded previews. It excludes JPEG encoding and card writes. Both shots used dual-channel DMA to write back all 5504 rows of the main image. Times can vary with image size, scene content and processor load.

### Troubleshooting

If L slots are missing, check the host version and both modules. Make sure the `LUT/` folder on the module card contains a `.LUT` and a `.Y3D` with the same base name. If selection fails, wait for processing to finish and verify both files came from the same export. If the converter runs out of dictionary space, try a lower strength or a different Cube. [NP3 B slots](flexible-color.md#english) still use `CUSTOMPC/`.

### Implementation and acknowledgements

We thank the [Wonder Lantern Z30](https://github.com/WonderLantern/wonder-lantern-z30) developers and community testers for sharing their research and measurements.

- **Preview and JPEG output.** We drew on the Z30's [Direct-ISP and 64 MiB precomputed lookup approaches](https://github.com/WonderLantern/wonder-lantern-z30/blob/c347ad5acc3755b210b30b2067a0dbfc4fdee95f/README.md#L72). The Z 7II uses two files from one Cube, one for an approximate ISP preview and the other for a full 256³ lookup before JPEG encoding.
- **Tiled lookup.** We adopted the Z30's [128 × 8 pixel tiles](https://github.com/WonderLantern/wonder-lantern-z30/commit/7bfa428429871ae38fefdc82116c561d746ddf41) to reuse cached data across neighboring rows. The [discussion of ARM instructions and memory traffic in Issue #82](https://github.com/WonderLantern/wonder-lantern-z30/issues/82) also informed our work on NV16 luma and chroma processing.
- **In-place processing experiments.** Following the Z30's [WBWA cache alias research](https://github.com/WonderLantern/wonder-lantern-z30/blob/c347ad5acc3755b210b30b2067a0dbfc4fdee95f/src/z30_extensions/features/photo/pipeline.py#L260-L349), we tested accessing the same image memory through a second, cacheable address. Version 0.38.0 keeps the camera's original memory mappings and creates no temporary aliases.

#### Z 7II performance optimizations

- **Compressed lookup.** For each fixed chroma pair, the [converter](../tools/cube_to_lut/src/fit.rs) encodes 32 consecutive luma samples as one base value and three delta dictionary indices. This reduces a 64 MiB table at four bytes per entry to a 5.125 MiB payload. The camera [precomputes common near-neutral entries](../extensions/plugins/live_lut/full_pixels.h) and uses ARM `UADD8` to reconstruct the other entries without per-pixel interpolation.
- **Four cores across two EXPEED 6 processors.** The [secondary E6 JPEG task](../extensions/plugins/live_lut/still_jpeg.c) distributes tiles to a local helper and [two workers on the main E6](../extensions/plugins/live_lut/full_master.c) as they become available. Double buffering lets the helper queue a second tile while processing the first. Only the JPEG task writes results back to the original image.
- **Dual-channel DMA.** When the image layout permits and two channels are available, [DMA](../extensions/plugins/live_lut/jpeg_dma.h) transfers luma and chroma separately. The CPU synchronizes the cache for one plane while the other is in flight. With one channel the CPU copies the other plane. With no channels it copies both.
