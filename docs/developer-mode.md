# 开发者模式

适用于安装 `1.70-r5` 宿主的 Nikon Z 7II。使用 v0.48.0 或更新的整套卡载模块和配套电脑工具，即可通过 USB 自动重启。v0.47.0 仍可手动重启试用。首次使用时，在设定菜单最下面将「开发者模式」从 OFF 改为 ON，按 OK 保存到启动卡，再用 MTP/PTP 连接电脑。

从仓库根目录运行命令。Windows 使用 Python 3.12 和 `comtypes`，通过系统 MTP 驱动控制试启动，以下示例可将 `python3` 换成 `python`。Linux 使用 PyUSB。使用 WSL 时，确保重启后 USB 设备能重新接入同一环境。请只连接一台 Z 7II。

## 自动换包和回退

将同一次构建的两个功能镜像 `Z72APP.BIN` 和 `Z72SLV.BIN` 放在候选目录，例如 `extensions/build_modules.py` 的成对输出。**不要把含有四个 BIN 的卡载安装目录当作候选目录。** 停止拍摄和传输，等卡灯熄灭，松开快门。重启期间保持电源开关 ON 和 USB 连接。

```sh
python3 -B tools/z72_dev.py boot-status
python3 -B tools/z72_dev.py deploy artifacts/candidate
```

`deploy` 自动识别启动卡，上传到该卡的 `Z72DEV` 目录，机身读回并校验 CRC32 后保存为 `.PAK`。工具安排一次性试启动，等待 USB 重连，核对启动卡、包号和主副 E6 就绪状态。已有排队任务时不会覆盖。

试用结束后，确认 `queued` 为空，执行以下命令自动回到稳定组合。

```sh
python3 -B tools/z72_dev.py restart
```

| 当前状态 | 操作 |
| --- | --- |
| 已排队 | `restart` 启动排队的包。要取消排队，使用 `rollback`。 |
| 试用包正在运行，未排队 | `restart` 回到稳定组合。`rollback` 本身不会重启。 |
| 稳定组合正在运行，未排队 | 无需重启。`queued`、`trial`、`running` 均为空，`main_ready` 和 `slave_ready` 均为 true。 |

出现忙碌、已有定时唤醒任务或重连超时时，先用 `boot-status` 查看状态，避免重复下发。机身在执行试用包入口前消耗一次性选择记录。若试用包卡死、USB 无法连接，等卡灯熄灭后手动关机再开机。收工后可关闭开发者模式。

## 分步操作和其他工具

```sh
python3 -B tools/z72_dev.py check-pair artifacts/candidate
python3 -B tools/z72_dev.py stage artifacts/candidate --card cfb
python3 -B tools/z72_dev.py activate PACKAGE_ID
```

按 `boot-status` 的结果选卡，A 用 `--card cfb`，B 用 `--card sd`。将 `PACKAGE_ID` 换成上传返回的包号。可直接用 `activate` 选择卡上已有的包。然后运行 `restart`，或手动关机、等卡灯熄灭再开机，用 `wait-boot PACKAGE_ID` 或 `wait-boot stable` 核验。

`status`、`preview`、`capture` 使用 PyUSB，后两项还需要 gphoto2。双 E6 GDB 检查点可作为候选包试启动。 [构建及调试说明](../tools/usb_gdb/README.md)

```sh
python3 -B tools/z72_dev.py status
python3 -B tools/z72_dev.py preview artifacts/dev-preview
python3 -B tools/z72_dev.py capture artifacts/dev-capture
```

## English

Use the `1.70-r5` host and a matching set of v0.48.0 or newer card modules and computer tools for automatic restarts. With v0.47.0, use the power switch. At the bottom of the Setup Menu, set **开发者模式** (Developer mode) to ON and press OK. The switch defaults to OFF and is saved on the startup card. Connect one Z 7II over MTP/PTP.

Use Python 3.12 from the repository root. Windows can use `comtypes` with the built-in MTP driver for trial commands. Linux uses PyUSB. With WSL, make sure the device reconnects to the same environment after each restart. The `status`, `preview` and `capture` commands use PyUSB. The last two also require gphoto2.

1. Put the main and secondary feature images from the same build in a candidate directory as `Z72APP.BIN` and `Z72SLV.BIN`. Keep the four-file installation directory separate. Stop shooting and transfers, wait for the card light to go out and release the shutter button. Leave the power switch ON and keep USB connected.
2. Run `python3 -B tools/z72_dev.py boot-status`, then `python3 -B tools/z72_dev.py deploy artifacts/candidate`. The tool selects the startup card. The camera reads back the upload, checks CRC32 and saves the pair under `Z72DEV`. The tool queues a single trial, restarts the camera, reconnects and checks the card, package ID and both E6 modules. It preserves an existing queue.
3. When finished, check that `queued` is empty and run `python3 -B tools/z72_dev.py restart` to return to the stable pair. If a trial is queued, `restart` boots that trial instead. Use `rollback` to cancel a queued trial without restarting.

For manual staging, use `stage` with `--card cfb` for A or `--card sd` for B. Use `activate PACKAGE_ID` to select the uploaded pair or a previously staged one. Run `restart` or cycle the power switch and use `wait-boot PACKAGE_ID` or `wait-boot stable` to verify startup.

If the camera is busy, has a scheduled wake-up or times out, check `boot-status` before retrying. The loader consumes the trial selection before entering the candidate. If the trial hangs and USB becomes unavailable, wait for the card light to go out and cycle the power switch. [Dual E6 GDB checkpoint guide](../tools/usb_gdb/README.md)
