# Z 7II 照片 3D LUT 转换器

Windows x64 图形工具。每份配方生成两个同名文件。相机用 `.LUT`（ISP1）近似预览，用 `.Y3D`（Y3D2）在 JPEG 编码前执行完整的 256³ YCbCr 查表。预览按「标准」sRGB 校准。

1. 打开 `cube-to-lut.exe`，选择 2–65 阶 SDR 3D `.cube`。支持 DOMAIN_MIN、DOMAIN_MAX 和 LUT_3D_INPUT_RANGE。请先在调色软件中处理 Log 转换和 1D 前置曲线。
2. 选择输出目录，按需编辑文件名。名称主体可用 1–19 个英文字母、数字、空格、短横线或下划线。已有文件不会被覆盖。
3. 设置强度（0–100%，默认 100%），点击「生成 .LUT + .Y3D」。若差分字典容量不足，请降低强度重试或换用其他配方。转换器不会有损压缩。
4. 把两份文件一起放入加载卡根目录的 `LUT/`。使用 1.70-r5 和配套的双模块，完整关机再开机，在照片 i 菜单「设定优化校准」中选择 L01–L16。

## Build on Windows

With stable Rust and the MSVC build tools installed, run `cargo build --release --locked` in this folder. Open `target/release/cube-to-lut.exe`.

Select an SDR 3D Cube (size 2–65), choose a short ASCII name and strength (0–100%), then click **生成 .LUT + .Y3D**. Keep the preview and full JPEG lookup together in `LUT/` on the module card. Use host 1.70-r5 and matching main and slave modules. Power-cycle and select an L slot under **Photo i → Set Picture Control**. If the lossless dictionary fills up, try a lower strength or another Cube.
