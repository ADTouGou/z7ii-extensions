# 开发者模式下查看日志和卡上文件

在机身设定菜单开启「开发者模式」，用 MTP/PTP 连接电脑。当前运行的**功能组合**须包含 v0.49.0 新增的 USB 日志和文件服务。仅更新电脑脚本或切回不带服务的旧组合时，相机无法响应这两组命令。Windows 使用 Python 3.12 和 `comtypes`。从仓库根目录运行下列命令。

## 诊断日志

| 命令 | 结果 |
| --- | --- |
| `python -B tools/z72_dev.py log` | 读取当前诊断快照，包含主副核异常状态，不写卡 |
| `python -B tools/z72_dev.py log --follow` | 每秒重新采集快照，按 Ctrl+C 结束 |
| `python -B tools/z72_dev.py log --export` | 执行一次与机身「导出日志」相同的保存，显示编号和内容 |
| `python -B tools/z72_dev.py log --list` | 列出启动卡上已有的诊断日志及异常附件 |
| `python -B tools/z72_dev.py log --id 007` | 查看编号 007 的日志 |
| `python -B tools/z72_dev.py log --source master` | 查看主 E6 保存的异常记录。副核使用 `slave`，可搭配 `--id 007` 查看历史附件 |
| `python -B tools/z72_dev.py log --download artifacts/live` | 将当前快照和可用的主副核异常记录直接下载到电脑 |
| `python -B tools/z72_dev.py log --export --download artifacts/new` | 在启动卡导出，再下载该编号的日志和附件 |
| `python -B tools/z72_dev.py log --id 007 --download artifacts/set007` | 下载已有的 007 号日志及附件 |

编号文件在启动卡的 `EXTENSIONS` 或短目录 `Z72EXT` 下。主日志为 `Z72DGnnn.LOG`，主副 E6 异常附件分别为 `EXMASnnn.LOG`、`EXSLAnnn.LOG`。没有可读记录时不生成相应附件。异常记录可能来自之前的启动，查看时核对时间。下载保留原始字节，终端预览转义控制字符。实时查看每次读取快照，内容有变化时输出。

### 原厂错误履历

机身「导出日志」、USB 快照和 USB 导出共用 `[error_history]` 段。它读取 C 1.70 的错误履历内存副本，不会清除或改写原厂记录。启动后仍可能看到之前的错误。`entry0` 最新，`entry4` 最早。同一次故障可能写入多条记录，5 个槽位不一定对应 5 次故障。

- `clock` 是采集时的机身时钟，以十进制秒表示。每个 `entry` 中的字段按 `fields` 顺序以十六进制列出。
- `type` 是原厂记录的错误类型。`code` 为附加的 16 位字段。`time` 和 `clock` 共用 2000-01-01 00:00:00 UTC 起点。用 `clock - int(time, 16)` 计算相对采集时间的秒数，核对期间是否调过机身时钟。
- `value` 保留写入时的原厂属性 `0x3C05` 值，`arg0` 至 `arg4` 保留其余五个参数。`status=changing` 表示两次采样间记录有变化，本次不输出混合数据，稍后可重新读取。

故障后应尽早导出，避免新错误挤掉旧记录。先比对时间，再结合 `EXMAS`、`EXSLA` 附件判断。错误履历可能记录的是重新启动时的检查结果，不能仅凭该记录认定复位原因。

## A 卡和 B 卡

路径以 `A:/` 或 `B:/` 开头，省略盘符时从启动卡根目录解析。目录路径以 `/` 结尾，或使用 `--list`。文件操作只读，不限定扩展名。文件和目录下载都使用不存在的电脑路径。

```sh
python -B tools/z72_dev.py file A:/
python -B tools/z72_dev.py file B:/DCIM --list
python -B tools/z72_dev.py file A:/EXTENSIONS/Z72DG007.LOG
python -B tools/z72_dev.py file B:/Z72APP.BIN --hex --offset 64 --length 128
python -B tools/z72_dev.py file A:/Z72APP.BIN --download artifacts/loader.bin
python -B tools/z72_dev.py file B:/DCIM/100NZ7_2/ --download artifacts/photos
python -B tools/z72_dev.py file A:/EXTENSIONS/ --follow
python -B tools/z72_dev.py file B:/TEST/trace.txt --follow
```

默认预览 4096 字节，`--length` 可指定 1 至 65536 字节。二进制内容可用 `--hex`。下载文件夹会递归读取子目录。原厂路径接口使用反斜线，工具会转换分隔符。含盘符的完整路径经 UTF-8 编码后不能超过 255 字节。遇到原厂服务无法识别的长文件名，可尝试目录列出的短名。

跟踪模式每次采样后释放 USB，再等待一秒。目录跟踪显示当前层的条目、大小等变化，文件跟踪显示尾部窗口的变化，无法保证捕获两次采样之间被覆盖的数据。切包或出现待启动记录时停止跟踪。排队情况用 `python -B tools/z72_dev.py usb-status` 查看。

开发者模式下，已连接的电脑可以读取两张卡上的照片、设置和异常记录。仅连接可信电脑，使用结束后关闭开发者模式。

## English

With the v0.49.0 feature pair running, turn on **Developer mode** in the Setup Menu and connect one Z 7II over MTP/PTP. Run the commands below from the repository root with Python 3.12. Windows uses `comtypes` with the built-in MTP driver. Linux uses PyUSB. Both commands depend on the running feature pair, so switching to an older or standalone pair can make them unavailable.

**Diagnostics.** Run `python -B tools/z72_dev.py log` to read a snapshot without writing to the card. Use `--follow` for live updates, `--export` to save a new numbered set on the startup card, `--list` to list saved sets or `--id 007` to read a particular set. Use `--source master` or `--source slave` for a single E6 exception record. The records can predate this boot. Check the timestamps.

```sh
python -B tools/z72_dev.py log --export --download artifacts/new
python -B tools/z72_dev.py log --id 007 --download artifacts/set007
python -B tools/z72_dev.py file A:/
python -B tools/z72_dev.py file B:/DCIM/ --follow
python -B tools/z72_dev.py file A:/Z72APP.BIN --hex --offset 64 --length 128
python -B tools/z72_dev.py file B:/EXTENSIONS/ --download artifacts/settings
```

### Camera error history

The camera’s **Export log**, USB snapshots and USB exports share the read-only `[error_history]` section. On C 1.70, `entry0` is the newest of five slots. Several entries can come from one incident, and older records can survive a restart.

Export promptly. The decimal `clock` and hexadecimal `time` fields count seconds since 2000-01-01 00:00:00 UTC. Subtract `int(time, 16)` from `clock` to estimate the age of a record, allowing for clock adjustments. The `fields` line lists entry values in order. If `status=changing` appears, read again once the records settle. Compare timestamps with the `EXMAS` and `EXSLA` attachments. A record may reflect checks at startup and cannot by itself establish why the camera restarted.

### Files on both cards

**Files.** Prefix a path with `A:/` or `B:/`. Without a drive, the tool starts at the root of the startup card. End directory paths with a slash or pass `--list`. Use `--download` with a new local path to copy an entire file or directory tree. Files are read-only. The full card path must fit in 255 UTF-8 bytes. If a long name fails, try the short alias shown in the listing.

Previews default to 4096 bytes. Select 1 to 65536 bytes with `--length`. Use `--follow` to watch the tail of a file or changes to the immediate directory listing. The tool releases USB between samples and waits one second. It can miss changes overwritten between samples. Stop with Ctrl+C.

**Privacy.** Developer mode gives the connected computer read access to both cards, including photos, settings and exception records. Use a trusted computer and switch the mode off when finished.
