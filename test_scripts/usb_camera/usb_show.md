# USB 摄像头调用记录（ELF2 / RK3588）

> 经实测，**只有下面这一条命令**在当前环境下能够顺利打开 USB 摄像头并在 VNC 桌面里看到画面。
> 其它尝试（`ffmpeg` 单帧截图、`v4l2-ctl --stream-to`、`mpv av://v4l2:...` 等）都失败了，详见末尾"踩坑记录"。

## 一、设备信息

| 项目 | 值 |
|---|---|
| 摄像头型号 | Microdia "Integrated Camera: Integrated C"（DL-210722） |
| 厂商/产品 ID | `0c45:64ab`（`lsusb`） |
| 设备节点 | `/dev/video21`（video capture）/ `/dev/video22`（metadata，不用） |
| 固定路径（推荐） | `/dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0` |
| 媒体设备 | `/dev/media2` |
| 驱动 | `uvcvideo`（Linux 5.10.209） |
| 最大分辨率 | 1920×1080 MJPG（本测试用 1280×720） |
| 板子 | ELF2（`elf2-desktop`，`192.168.137.232`） |
| 桌面 | GNOME via GDM3，X11 `:0` |

## 二、✅ 唯一可用的命令：VNC 桌面里实时显示 USB 摄像头

> **适用环境：板子上开了 VNC（`x11vnc -display :0`），你在 VNC 终端或 SSH 转发到桌面后执行。**

```bash
DISPLAY=:0 XAUTHORITY=/run/user/1000/gdm/Xauthority \
gst-launch-1.0 \
  v4l2src device=/dev/video21 ! \
  image/jpeg,width=1280,height=720,framerate=30/1 ! \
  jpegdec ! \
  videoconvert ! \
  videoscale ! \
  video/x-raw,width=640,height=360 ! \
  ximagesink sync=false
```

### 参数说明

| 参数 | 作用 |
|---|---|
| `DISPLAY=:0` | 视频窗口要画在 VNC 的 X 桌面上，所以必须用 `:0` |
| `XAUTHORITY=/run/user/1000/gdm/Xauthority` | 通过 GDM 的 Xauthority 拿到写 `:0` 的权限 |
| `v4l2src device=/dev/video21` | 从 USB 摄像头采集 MJPG 流 |
| `image/jpeg,width=1280,height=720,framerate=30/1` | 协商到 1280×720 @ 30fps |
| `jpegdec` | USB 摄像头输的是 MJPEG，必须解 |
| `videoconvert` | 颜色空间转换 |
| `videoscale` + `video/x-raw,width=640,height=360` | 缩到 640×360，窗口不会撑满 |
| `ximagesink sync=false` | 用 X11 直接画图（比 `xvimagesink` 兼容性更好） |
| `sync=false` | 不做音视频同步，USB 摄像头没有音频 |
| 删掉最后一个 `videoscale ! video/x-raw,width=640,height=360 !` 段 | 就会显示原始 1280×720 全尺寸 |

### 退出方式

- 窗口里按 `Ctrl+C`；
- 或者从 `pgrep -af gst-launch` 拿到 PID 后 `kill <PID>`。

### 一次截图版本（命令二的简化版）

如果你只想截一帧，可以用下面这条（这条在我们这边的实测中也成功了）：

```bash
gst-launch-1.0 -e \
  v4l2src device=/dev/video21 num-buffers=1 ! \
  image/jpeg,width=1280,height=720,framerate=30/1 ! \
  jpegparse ! \
  filesink location=/tmp/usb_cam.jpg
```

```bash
ls -l /tmp/usb_cam.jpg
file /tmp/usb_cam.jpg
```

这条不需要 `DISPLAY`，适合在纯 SSH 终端里跑；图存下来后用 `scp` 拉回宿主机看。

---

## 三、踩坑记录（这些命令在我们这边都失败了，仅供参考）

| 尝试的命令 | 失败现象 | 根因 |
|---|---|---|
| `ffmpeg -use_libv4l2 -f v4l2 -input_format mjpeg -video_size 1280x720 -i /dev/video21 -frames:v 1 /tmp/usb_cam.jpg` | `Unable to find a suitable output format for 'v4l2'` / `ioctl(VIDIOC_DQBUF): No such device` | 当前 ffmpeg 在 Microdia + RK3588 上 mjpeg→mjpeg 单帧输出不工作；Microdia 流关闭后偶发 `DQBUF` 错误 |
| `v4l2-ctl -d /dev/video21 --set-parm 30 ... --stream-mmap --stream-to=...` | `Bad file descriptor` / 没文件 | v4l2-ctl 的 stream-to 不能处理 MJPG（输出无容器头） |
| `mpv --vo=gpu av://v4l2:device=/dev/video21:input_format=mjpeg` | 后台启动后立刻退出，无 log | libavformat 对 `av://v4l2:` URL 解析兼容问题 |
| `mpv` 前台跑 | 报 `tvi: Cannot capture` / 加载格式失败 | 同上 |

### 推荐的设备路径

不管命令行怎么写，**程序里永远写固定路径**：

```bash
ls -l /dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0
# -> ../../video21
```

下次 USB 插别的口或机器冷启动，`/dev/videoN` 编号会变，但 `by-id` 不会。

---

## 四、常见排错

```bash
# 1) 设备在不在
ls -l /dev/video21 /dev/v4l/by-id/*

# 2) 谁在占用
fuser /dev/video21 2>&1
pgrep -af cheese ; pgrep -af guvcview ; pgrep -af gnome-control-center

# 3) 摄像头是不是被卡死（kernel 流没释放）：拔插一次
#    控制台/SSH 下：
lsusb | grep 0c45:64ab
#    拔掉 → 等 2s → 插回去。再看 /dev/video21 是否回来。

# 4) 当前帧率/格式
v4l2-ctl -d /dev/video21 --all | head -40
```

**结论**：本环境下，**唯一能稳定跑通的就是 `gstreamer` + `v4l2src → jpegdec → ximagesink`**，按上面的命令在 VNC 终端里跑即可。
