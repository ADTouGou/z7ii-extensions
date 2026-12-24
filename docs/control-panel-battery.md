# 控制面板电量显示 / Control panel battery %

[English](#english)

需要 Nikon Z 7II 和 `1.70-r5` 宿主。在「设定菜单 → 控制面板电量显示」中选择「启用」后，肩屏（控制面板）的电池图标左侧显示电量百分比。**默认关闭**，与后屏的[电量百分比显示](battery-percent.md)分别设置。设置保存在模块加载卡的 `EXTENSIONS/PANELBAT.CFG`。

<img src="images/z7ii-control-panel-battery.png" alt="肩屏电池图标左侧显示电量 67 / Control panel showing 67 beside the battery icon" width="350">

上图根据 Z 7II 实机日志中的肩屏数据绘制。 / Drawn from the control panel data in a Z 7II log.

<img src="images/z7ii-control-panel-battery-menu-zh.png" alt="设定菜单中的「控制面板电量显示」和它的选项页" width="640">

菜单截图来自模拟器，不是实机画面。上排为简体中文（开启），下排为繁体中文（关闭）。

- 显示 1 到 99，满电也显示 99。数字使用原厂曝光补偿的两位数位置，中间的空隙是小数点的位置。肩屏芯片没有百分号图形，所以只显示数字。
- 设置曝光补偿后，该位置照常显示曝光补偿值（视频模式下只有 ± 图标），归零后重新显示电量。原厂隐藏电池图标时，数字也会隐藏，例如按住释放模式键或 ISO 键时。
- 设置闪光补偿后，肩屏左侧会出现原厂闪光补偿图标，旁边的数字仍是电量。
- 拍摄长曝光时，[肩屏长曝光倒计时](shoulder-countdown.md)照常显示，电量数字保留。
- 照片取景中，电量变化后约 3 秒内更新。在菜单、回放和视频模式下，要等原厂下次刷新肩屏才会更新，在此之前可能是旧值。
- 安装电池手柄时，显示当前供电电池的电量。使用 AC 适配器供电时不显示数字。

已用基于 v0.39.4 的测试模块在 Z 7II 实机验证开启和关闭，取景、菜单、回放和视频中的显示，以及设置曝光补偿和按住 ISO 键时的变化。其余情况只通过 ARM 回放检查，包括满电、电量变化、视频模式下的曝光补偿、闪光补偿、释放模式键、与长曝光倒计时同时显示、电池手柄和 AC 适配器。如果没有显示电量，可在「设定菜单 → 导出日志」保存日志，查看其中的 `[control_panel_battery]`。 [导出日志](firmware-version.md#导出日志--export-log)

## English

Requires a Nikon Z 7II with host firmware `1.70-r5`. Set **Setup Menu → Control panel battery %** to **Enable** to show the battery percentage to the left of the battery icon on the control panel (top display). The setting is **off by default** and separate from the rear-screen [Battery percentage display](battery-percent.md). It is saved in `EXTENSIONS/PANELBAT.CFG` on the module card.

<img src="images/z7ii-control-panel-battery-menu-en.png" alt="Control panel battery % in the Setup Menu and its page" width="640">

Menu screenshots from an emulator, not a camera. Top: on. Bottom: off.

- The number runs from 1 to 99, so a full battery also reads 99. It uses the two digits of Nikon's exposure compensation display, and the gap between them is where the decimal point goes. The panel's chip has no percent sign, so only the number appears.
- When exposure compensation is set, Nikon's value takes this spot. In video mode, only Nikon's ± icon appears. The battery number returns when compensation is back at 0. The number also disappears whenever Nikon hides the battery icon, for example while you hold the ISO or release mode button.
- When flash compensation is set, Nikon's flash compensation icon appears at the left of the panel. The digits beside it still show the battery.
- During a long exposure, the [exposure countdown](shoulder-countdown.md#english) shows as usual, and the battery number stays.
- In photo live view, a new percentage appears within about 3 seconds. In menus, playback, and video mode, it waits for Nikon's next panel refresh and may be out of date until then.
- With a battery grip, the number is for the battery supplying power. No number appears when an AC adapter supplies power.

A test module based on v0.39.4 was checked on a Z 7II: turning the setting on and off, live view, menus, playback, video, exposure compensation, and holding the ISO button. The other cases were checked only in ARM replay, including a full battery, a changing percentage, exposure compensation in video mode, flash compensation, the release mode button, the number together with the exposure countdown, a battery grip, and an AC adapter. If the number is missing, use **Setup Menu → Export log** and check the `[control_panel_battery]` section. [Export log](firmware-version.md#导出日志--export-log)
