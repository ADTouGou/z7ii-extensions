# 视频 g2 自定义控制

从 v0.46.0 起，在视频模式进入 **自定义设定菜单 → g2 自定义控制**。右侧两列显示按键和当前分配，左侧显示选中按键的名称、功能和机身位置。移动焦点查看预览，按 OK 更改分配。镜头控制环不可用时，该格隐藏，导航会跳过它。

| Fn1 已分配「屏幕截图」 | 播放按钮保留原厂功能 |
| --- | --- |
| ![Fn1 高亮，左侧正面机身图标出按键位置](images/movie-af/g2-fn1-screenshot.png) | ![播放按钮高亮，左侧切换为机身背面图](images/movie-af/g2-playback-button.png) |

视频 g2 和[照片 f2](f2-custom-controls.md) 分别保存设置。以下 12 个按键可使用扩展功能，每个按键一次分配一项。录像键保留启停录像功能。

- Fn1、Fn2、AF-ON、辅助选择器中央
- 播放、释放模式、删除
- 上、下、左、右和 OK

## 常用设置

1. **切换区域**。选择「AF 区域模式」直接指定一个区域，或选择「循环切换 AF 区域模式」，勾选多个区域后选「完成」。每个按键有独立列表。[可选区域](af-area-shortcut.md#movie-g2)
2. **切换主体**。在视频拍摄菜单开启「宽区域主体切换」，用方向键或分配为相应方向的 g2 按键选择区内主体。外框保持原位。[识别框实机截图](subject-af-multiple-boxes.md#movie-af)
3. **截取屏幕**。要同时截取视频待机画面和菜单，建议将 Fn1 设为「屏幕截图」。菜单中也可使用 Fn2、AF-ON 或辅助选择器中央。后背按键在菜单中保留导航和确认功能。录像中和视频回放时不截图。[格式和保存位置](screen-capture.md#movie-capture)

按键分配、循环列表和宽区域主体切换保存在加载卡的 `G2AF.CFG`，视频 C1／C2 使用 `MOVWIDE.CFG`。配置目录为 `EXTENSIONS`，FAT32 卡为 `Z72EXT`。

## English

In movie mode, open **Custom Settings Menu → g2 Custom controls**. The two columns on the right show assignments. The camera diagram on the left highlights the selected control. Press OK to change it. The grid skips the lens control ring when unavailable.

Movie g2 settings are independent of [photo f2](f2-custom-controls.md). Assign one action per control to Fn1, Fn2, AF-ON, the sub-selector center, playback, release mode, delete, the four directions or OK. The movie-record button still starts and stops recording.

- Assign a [fixed AF area or a cycle](af-area-shortcut.md#movie-g2). Check the areas for that button and choose **Done**.
- Enable **Movie Shooting Menu → Wide-area subject switching**. Use a direction or a g2 button assigned to that direction to [select another subject](subject-af-multiple-boxes.md#movie-af) without moving the area.
- For [screen capture](screen-capture.md#movie-capture) in both standby and menus, use Fn1, Fn2, AF-ON or the sub-selector center. Rear controls retain menu navigation. Capture is unavailable during recording and movie playback.

The module card stores movie assignments, cycles and subject switching in `G2AF.CFG` and movie C1/C2 in `MOVWIDE.CFG`, under `EXTENSIONS` or `Z72EXT` on FAT32.
