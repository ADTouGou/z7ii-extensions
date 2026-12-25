# Custom DISP pages / 自定义 DISP 页面

In photo mode, use **Setup Menu → Custom monitor shooting display** for the rear LCD and **Setup Menu → Custom viewfinder shooting display** for the electronic viewfinder (EVF). Each has its own **Custom pages** switch, enabled pages, component choices and remembered selection. The monitor defaults to On and the viewfinder to Off. Select **Custom pages → Enable** in the viewfinder menu to use its presets. DISP skips disabled pages. Each output must keep at least one page enabled. The menus support English, Simplified Chinese and Traditional Chinese.

照片模式下，设定菜单中依次提供「自定义 LCD 拍摄显示」和「自定义 EVF 拍摄显示」。后屏和取景器分别保存总开关、页面开关、各页组件和当前页。后屏默认启用，取景器默认关闭。要使用取景器预设，请在取景器菜单启用「自定义页面」。DISP 跳过禁用页面，每个显示设备至少保留一页。菜单支持简体中文、繁体中文和英文。

| Page / 页面 | Default components / 默认组件 |
| --- | --- |
| Standard / 标准 | Shooting information and framing grid / 拍摄信息、取景网格 |
| Minimal / 极简 | Shutter speed, aperture, and ISO / 快门速度、光圈、ISO |
| Composition / 构图 | Framing grid and virtual horizon / 取景网格、水平仪 |
| Exposure / 曝光 | Shooting information, histogram, and photo highlights / 拍摄信息、直方图、照片加亮 |
| Information display / 参数信息页 | Rear monitor only, excluded by default / 仅后屏，默认不加入循环 |

Turning off **Custom pages** restores the native DISP cycle for that output. Each preset has a page switch, shooting information selection, framing grid style, and switches for the histogram, virtual horizon and photo highlights. **Reset preset** restores its default components and keeps the page switch. On the monitor, **Information display** has its own switch and can be the only enabled page. Its contents and orientation remain native.

关闭「自定义页面」后，相应的显示设备恢复原厂 DISP 循环。每套预设分别设置「页面启用」「拍摄信息」「取景网格」「直方图」「水平仪」「照片加亮」。「恢复预设」恢复该页默认组件，保留页面启用状态。后屏的「参数信息页」有独立开关，也可作为唯一启用的页面，内容和方向沿用原厂界面。

Presets with the virtual horizon enabled use the style selected under **Setup Menu → Virtual horizon style**. [Virtual horizon style](virtual-horizon.md#english)

启用「水平仪」的预设使用「设定菜单 → 水平仪样式」中选择的样式。 [水平仪样式](virtual-horizon.md)

Use **Setup Menu → Battery percentage display** to control battery percentage for photo and movie live view. The global switch defaults to off and operates independently of the DISP presets. [Battery percentage display](battery-percent.md)

在「设定菜单 → 电量百分比显示」可统一控制照片和视频取景的电量显示。此全局开关默认关闭，独立于 DISP 预设。 [电量百分比显示](battery-percent.md)

The global battery percentage setting also applies to movie LCD standby and recording. Custom DISP presets apply only in photo mode.

全局电量百分比开关也适用于视频 LCD 的待机和录制。自定义 DISP 预设仅适用于照片模式。

## Shooting information / 拍摄信息

**Shooting info** opens eight independent switches. Each preset saves its own selection; the parent row always shows `--` to indicate a submenu, while its child switches show ON/OFF. Minimal starts with the three exposure fields but can also display other groups when selected. Labels and status values use the native Setup Menu columns. Seven rows are visible at once, and the native scrollbar indicates the additional page containing the eighth option.

「拍摄信息」进入八项独立开关的子菜单，每套预设分别保存。上一级始终显示 `--`，提示该项有子菜单；子菜单各项显示 ON／OFF。极简页初始开启前三项，也可手动加入其他信息组。名称和状态采用原厂设定菜单的左右列布局，一次显示七行，右侧原厂滚动条提示第八项所在的下一页。

| Group / 信息组 | Display / 显示内容 |
| --- | --- |
| Shutter speed / 快门速度 | Shutter speed value / 快门速度 |
| Aperture / 光圈 | Aperture value / 光圈值 |
| ISO sensitivity / ISO感光度 | ISO and its automatic status / ISO 及自动状态 |
| Shooting mode / 拍摄模式 | P, A, S, M, and related modes / P、A、S、M 等模式 |
| Release mode / 释放模式 | Single-frame, continuous, and related release information / 单张、连拍等释放模式信息 |
| Focus information / 对焦信息 | Native focus-mode information / 原厂对焦模式信息 |
| Other information / 其他信息 | Shutter type, Silent photography icon, white balance, vibration reduction, remaining shot count, and other status widgets / 快门类型、静音拍摄图标、白平衡、防抖、剩余可拍摄张数及其余状态控件 |
| Focal length display / 焦距显示 | Live focal length reported by an electronic lens, when enabled under **Setup Menu → Focal length display** / 电子镜头报告的实时焦距，需开启「设定菜单 → 焦距显示」 |

On the detailed photo live view and presets with **Other information** enabled, the ± icon shows exposure compensation as `+0.3Ev`, `-0.7Ev`, etc. The icon and value sit to the left of the **i** button on the landscape LCD, below the status icons in portrait, and above ISO in the viewfinder. At zero, `0.0Ev` appears only while adjusting compensation. The right-hand scale still shows manual metering and bracketing.

在照片实时取景的详细显示页和开启「其他信息」的预设中，± 图标旁以 `+0.3Ev`、`-0.7Ev` 等数值显示曝光补偿。横拍时图标和数值位于后屏 **i** 按钮左侧，竖拍时位于状态图标下方，在取景器中位于 ISO 上方。补偿为零时，仅在调整期间显示 `0.0Ev`。右侧标尺仍用于手动测光和包围曝光。

In **Framing grid**, choose Off, Follow d12, 2×2, 3×3, 4×4, or Golden ratio for each preset. The right column shows the saved choice. Choosing a specific style displays a grid for that preset even when d12 is off. A grid enabled in an older configuration becomes Follow d12. Highlight pattern and threshold come from Photo shooting highlights.

每套预设的「取景网格」都可选择关闭、使用 D12、2×2、3×3、4×4 或黄金分割，右栏显示当前选择。选定具体样式后，即使全局 d12 关闭，该预设也会显示网格。旧配置的网格开启对应「使用 D12」。照片加亮图案及阈值取自「照片拍摄加亮显示」。

The AF frame layer, unidentified controls, and native warnings retain their original behavior.

对焦框层、未识别控件和原厂警告沿用原有规则。

Rear LCD presets follow Auto rotate info. Switching displays restores the previous output's native masks and page, then applies the new output's enabled preset once the eye sensor transition has settled. The two visibility banks used in normal and AF operation follow the selected information groups. Histogram placement temporarily extends the active output's masks. Movie mode, menus, playback and magnified live view keep their existing display policies.

后屏取景预设遵循「自动旋转信息显示」。切换时先恢复原显示设备的掩码及页号，待眼感应器切换完成后再应用新设备上启用的预设。普通取景和对焦操作所用的两组显示掩码遵循信息组选项。直方图布局临时扩展当前设备的掩码。视频、菜单、回放及放大取景沿用原有显示规则。

The label **水平仪／水平儀** uses a small supplemental glyph set to avoid missing-character boxes.

「水平仪／水平儀」使用小型补充字库，避免缺字方框。

## Remembering the selected page / 记住当前页面

Each display remembers its own photo DISP page. When you switch displays, the selected page and its components return. After a power cycle, the module restores each display’s last saved page. If that page is disabled, it moves to the next enabled page in the cycle.

后屏和取景器分别记住各自的 DISP 页面。切换显示设备时会恢复对应的页面及其组件。关机再开机时，模块会恢复各自上次保存的页面。如果该页已禁用，便按循环顺序显示下一个启用页。

The module reads the settings directory on the card that loaded `Z72APP.BIN` (`EXTENSIONS`, or `Z72EXT` for short filenames). The monitor keeps `DISPDEV.CFG` and `DISPPAGE.CFG`. The EVF uses `EVFDISP.CFG` and `EVFPAGE.CFG`. In each pair the first file holds the layout and switches. The second stores the last selection after at least 0.4 seconds of idle time.

模块在加载 `Z72APP.BIN` 的卡上读取 `EXTENSIONS` 目录（短文件名时为 `Z72EXT`）。后屏沿用 `DISPDEV.CFG` 和 `DISPPAGE.CFG`，取景器使用 `EVFDISP.CFG` 和 `EVFPAGE.CFG`。前者保存组件和开关，后者在停止切页至少 0.4 秒后于空闲时保存页号。

## Verification / 验证

### v0.43.0 EVF 实机验证 / EVF hardware verification

Z 7 II 实机已验证 EVF 从「曝光」正常切回「标准」，以及眼感来回切换后，后屏和 EVF 分别恢复各自选中的页面。 [PR #39](https://github.com/JKWTCN/z7ii-extensions/pull/39)

A Z 7 II hardware test confirmed that EVF DISP cycles from Exposure back to Standard and that each display restores its selected page after switching with the eye sensor.

<img src="images/z7ii-disp-lcd-evf-setup.png" alt="设定菜单中的 LCD 和 EVF 自定义拍摄显示入口，两项均为 ON / Separate monitor and EVF Setup Menu entries, both On" width="480">

LCD 和 EVF 在设定菜单中各有一个入口。 / The monitor and EVF have separate Setup Menu entries.

<img src="images/z7ii-evf-disp-pages.png" alt="EVF 自定义页面菜单，列出标准、极简、构图和曝光 / The EVF menu lists Standard, Minimal, Composition, and Exposure" width="480">

EVF 页面开关。截图中只启用了「标准」。 / The EVF page switches, with only Standard enabled in this screenshot.

<img src="images/z7ii-evf-disp-standard.png" alt="EVF 标准页设置，网格 3×3，直方图、水平仪及照片加亮均已开启 / EVF Standard preset with 3×3 grid, histogram, virtual horizon, and highlights enabled" width="480">

EVF「标准」页的组件设置。 / Component settings for the EVF Standard preset.

### 早期后屏版本 / Earlier rear monitor builds

**Hardware verified:** on November 13, 2026, the user confirmed the 47,708-byte complete combined build, including the seven-item root menu, Chinese/English labels, and the global battery percentage switch. Enabling the setting saves the 80-byte v9 configuration; v1–v8 records leave it off and retain the existing page selections. Local menu/configuration and native icon-restoration checks passed.

**已实机验证：** 2026-11-13，用户确认 47,708 字节完整组合版本的七项主菜单、中英文标签和全局电量百分比开关通过实机验证。启用后采用 80 字节的 v9 配置，v1–v8 旧配置默认关闭此项并保留已有页面选择。本地菜单、配置和原厂电量图标恢复检查通过。

On November 13, 2026, the user confirmed the 42,748-byte combined build passed testing on a Z 7II. This update adds the independent focal-length switch, corrected native list columns and scrollbar, and the `--` submenu indicator to the previously verified custom DISP cycle, native information page, focus-operation masks, and horizon label.

2026-11-13，用户确认 42,748 字节完整组合版本已通过 Z 7II 实机验证。此次更新在此前已验证的自定义 DISP 循环、原厂参数信息页、对焦期间 LCD 显示掩码修订及「水平仪」标签基础上，增加独立焦距开关、修正原厂列表列布局与滚动条，并将子菜单入口标为 `--`，状态为**已实机验证**。

Local checks execute native visibility and input instructions, including 153 legacy visibility cases, 240 detailed-information cases, both LCD mask banks, information-page transitions, and restoration outside photo LCD live view. Menu/configuration checks cover 48 selections, legacy records, v8 persistence, reset, and last-page protection. Native list checks cover the final row, scrollbar geometry, visibility, and movement between both pages. Language checks cover 36 banks, 864 labels, and 165 glyph outlines.

本地检查执行原厂可见性及按键指令，覆盖 153 个原有显示组合、240 个细分信息组合、两组 LCD 掩码、参数页往返及退出恢复；菜单和配置检查覆盖 48 次选择、旧记录、v8 保存、恢复预设和最后一页保护。原厂列表检查覆盖末项选择、滚动条范围、显示及两页间移动。语言检查覆盖 36 个语言表、864 条标签及 165 个字形轮廓。

## 版本更新 / Version history

### v0.33.2

- 修复照片后屏自定义 DISP 开启水平仪时，切换到「静音拍摄」后静音图标消失的问题。静音图标跟随当前预设的「其他信息」开关。
- Fixed a missing Silent photography icon on custom photo DISP pages when the virtual horizon was enabled. The icon follows the current preset’s Other information setting.

### v0.33.1

- 修复照片后屏唤醒后自定义 DISP 可能回到第一页的问题。2026-12-11 在 Z 7 II 上确认，选择「极简」后，息屏再唤醒仍显示极简页。
- Fixed an issue that could reset Custom DISP to the first page when the rear monitor woke up in photo mode. A Z 7 II test on December 11, 2026 confirmed that the Minimal page stayed selected after wake-up.

### v0.31.0

- 修复照片切换到视频时，自定义 DISP 可能把照片参数信息页写入视频页码的问题。视频模式使用原厂 DISP 循环，返回照片模式后恢复自定义页面。2026-12-08 已通过 Z 7II 实机验证。
- Fixed a photo-to-movie handoff that could apply the photo information page to the movie DISP cycle and freeze the camera. Movie mode uses the stock DISP cycle, and Custom DISP resumes in photo mode. Verified on a Z 7II on December 8, 2026.

### v0.28.1

- 隐藏剩余可拍摄张数时，数字和括号一起消失。2026-12-04 已在 Z 7II 实机确认极简页和构图页隐藏张数及括号，切回标准页后完整恢复。
- Hiding the remaining shot count also hides its brackets. A Z 7II hardware test on December 4, 2026 confirmed that both disappear on the Minimal and Composition pages and return on the Standard page.

### v0.26.1

- 眼感切换期间暂缓自定义网格刷新，回到后屏且渲染器空闲后应用当前预设。实机对比反馈取景及眼感切换略快。
- Custom grid refresh waits until the rear LCD is active and the renderer is idle. The on-camera comparison reported a modest improvement in live view and eye-sensor switching.

### v0.26.0

- 照片后屏的各套自定义 DISP 预设可独立选择网格样式，右栏显示当前选择。
- 水平仪开启时，快门类型、白平衡和防抖图标跟随该预设的「其他信息」开关。2026-12-01，用户确认 `preview.54-disp.3` 试机包通过实机验证。
- Each photo rear-LCD Custom DISP preset can select its own grid style and show the selection in the right column.
- Shutter type, white balance, and vibration reduction follow the preset’s Other information setting when the virtual horizon is enabled. The user verified the `preview.54-disp.3` trial on camera on December 1, 2026.

### v0.1.0-preview.54

- 修复水平仪开启时，焦距左侧的防抖手形图标消失的问题。开启机身减震和该预设的「其他信息」即可显示图标，焦距仍由独立开关控制。2026-12-01 已通过 Z 7II 实机验证。
- Restores the vibration reduction hand icon beside the focal length when the virtual horizon is enabled. The preset’s Other information setting controls the icon when vibration reduction is on. Focal length remains independently selectable. Verified on a Z 7II on December 1, 2026.

### v0.1.0-preview.44

- 调整 ISO 或曝光补偿时保留当前自定义页面及实时直方图。按住 ISO 键时，即使预设关闭 ISO 显示，也会临时显示原厂 ISO 调整信息。松开后恢复预设。
- Keeps the current Custom DISP page and its live histogram visible during ISO and exposure compensation adjustments. Holding the ISO button temporarily shows the native ISO adjustment text even when the preset hides ISO. Releasing the button restores the preset.

### v0.1.0-preview.42

- 切换自定义页面时立即刷新网格，离开自定义页面时恢复所选网格。
- Refreshes the framing grid when switching Custom DISP pages and restores the selected grid when leaving them.

### v0.1.0-preview.15

- 全局「电量百分比显示」支持视频待机和录制时持续显示。
- The global Battery percentage display setting keeps the percentage visible in movie standby and during recording.

### v0.1.0-preview.10

- 在「参数信息页」下方加入全局「电量百分比显示」，与四套显示预设独立设置。
- Added the global Battery percentage display switch below Information display, independent of the four presets.

### v0.1.0-preview.9

- 加入独立的「焦距显示」开关，修正原厂列表布局与滚动条，子菜单入口显示「--」。
- Added the separate Focal length display switch, corrected the menu columns and scrollbar, and used -- to mark submenu entries.

### v0.1.0-preview.8

- 首次为照片模式后屏加入四套自定义 DISP 预设，支持独立选择显示组件，并可将原厂参数信息页纳入循环。
- Added four rear-screen Custom DISP presets for photo mode, with independently selectable display components and an option to include the native information display in the cycle.
- 提供细分拍摄信息、恢复预设和最后一页保护，调整对焦期间的后屏显示掩码。
- Added detailed shooting-information settings, preset reset, and protection against disabling the last page. Updated rear-screen visibility while focusing.
