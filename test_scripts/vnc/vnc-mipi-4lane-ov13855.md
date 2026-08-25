# 二、VNC 中调用 OV13855 摄像头

## 1. 本次问题的最终结论

OV13855 摄像头本身、MIPI CSI、RKISP、`/dev/video11` 以及
`NV12 640×480 @ 30 FPS` 均已验证正常。

本次最初无法显示画面的原因不是摄像头，而是 **图形显示后端不匹配**：

- 当前 ELF2 桌面实际运行在 Xorg `:0`
- `x11vnc` 抓取的也是 Xorg `:0`
- MobaXterm 通过 TCP `5903` 连接 x11vnc
- 原测试命令使用了 `waylandsink`
- 当前环境不是可直接使用 `waylandsink` 的 Wayland 会话
- 普通 SSH / 串口终端中的 `DISPLAY`、`WAYLAND_DISPLAY` 默认又是空的

因此，摄像头可以正常采集，但 GStreamer 找不到正确的图形显示目标。

本次真正有效的修改是：

```text
waylandsink
    ↓
ximagesink
```

同时在运行显示程序前显式指定：

```bash
export DISPLAY=:0
export XAUTHORITY=/run/user/1000/gdm/Xauthority
```

最终显示链路为：

```text
OV13855
   ↓
MIPI CSI
   ↓
RKISP
   ↓
/dev/video11
   ↓
GStreamer
   ↓
videoconvert
   ↓
ximagesink
   ↓
Xorg DISPLAY=:0
   ↓
x11vnc
   ↓
TCP 5903
   ↓
MobaXterm VNC
```

---

## 2. `DISPLAY=:0` 与 VNC 端口 `5903` 的区别

这两个值表示完全不同的东西，不应混淆。

### X11 DISPLAY

当前 ELF2 图形桌面为：

```text
:0
```

可以通过下面命令确认：

```bash
ls -l /tmp/.X11-unix/
```

如果存在：

```text
X0
```

说明当前 X Server 就是：

```text
DISPLAY=:0
```

所以 x11vnc 使用：

```bash
-display :0
```

图形程序也使用：

```bash
export DISPLAY=:0
```

### VNC TCP 端口

x11vnc 对 Windows / MobaXterm 暴露的是：

```text
5903
```

配置参数：

```bash
-rfbport 5903
```

Windows / MobaXterm 连接：

```text
192.168.137.232:5903
```

日志中：

```text
The VNC desktop is: elf2-desktop:3
```

这里的 `:3` 对应 VNC 端口号 `5900 + 3 = 5903`，并不表示 Linux
图形桌面应设置为 `DISPLAY=:3`。

正确关系：

```text
Xorg DISPLAY=:0
        ↓
x11vnc -display :0
        ↓
x11vnc -rfbport 5903
        ↓
MobaXterm 连接 192.168.137.232:5903
```

---

## 3. 先确认 OV13855 设备节点

执行：

```bash
v4l2-ctl --list-devices
```

当前板卡已经验证：

```text
rkisp_mainpath (platform:rkisp0-vir0):
        /dev/video11
        /dev/video12
        /dev/video13
        /dev/video14
        /dev/video15
        /dev/video16
        /dev/video17
```

本项目使用：

```text
/dev/video11
```

---

## 4. 验证摄像头采集，不显示画面

下面这条命令只测试摄像头采集链路，`fakesink` 会直接丢弃视频帧，
**因此不会弹出窗口**：

```bash
gst-launch-1.0 -v v4l2src device=/dev/video11 num-buffers=30 ! \
video/x-raw,format=NV12,width=640,height=480,framerate=30/1 ! \
fakesink
```

本板已验证成功，正常现象包括：

```text
Pipeline is PREROLLED
Setting pipeline to PLAYING
rockchip-mipi-csi2 ... stream ON
...
Got EOS
...
rockchip-mipi-csi2 ... stream OFF
```

这证明：

```text
OV13855
→ MIPI CSI
→ RKISP
→ /dev/video11
→ NV12
→ 640×480@30
```

链路正常。

---

## 5. 拍一张 JPEG 验证摄像头

不依赖桌面显示，可以直接采集一帧：

```bash
gst-launch-1.0 -v v4l2src device=/dev/video11 num-buffers=1 ! \
video/x-raw,format=NV12,width=640,height=480 ! \
mppjpegenc ! filesink location=$HOME/ov13855_test.jpg
```

检查：

```bash
ls -lh ~/ov13855_test.jpg
file ~/ov13855_test.jpg
```

本次已经成功生成：

```text
~/ov13855_test.jpg
```

---

## 6. VNC 中实时显示摄像头的最终有效命令

### 第一步：指定 Xorg 桌面

如果是在 SSH、串口等普通终端运行：

```bash
export DISPLAY=:0
export XAUTHORITY=/run/user/1000/gdm/Xauthority
```

可检查：

```bash
echo "$DISPLAY"
echo "$XAUTHORITY"
```

应看到：

```text
:0
/run/user/1000/gdm/Xauthority
```

还可以验证 X11：

```bash
xdpyinfo -display :0 | head
```

如果可以正常输出 X Server 信息，说明当前终端可以访问桌面。

### 第二步：实时显示 OV13855

本次已经实测成功：

```bash
gst-launch-1.0 v4l2src device=/dev/video11 ! \
video/x-raw,format=NV12,width=640,height=480,framerate=30/1 ! \
videoconvert ! ximagesink sync=false
```

此时应在 MobaXterm VNC 桌面中弹出 `gst-launch-1.0` 窗口并实时显示
OV13855 画面。

退出使用：

```text
Ctrl+C
```

---

## 7. 为什么之前的 `waylandsink` 失败

原命令：

```bash
gst-launch-1.0 v4l2src device=/dev/video11 ! \
video/x-raw,format=NV12,width=640,height=480,framerate=30/1 ! \
waylandsink
```

出现：

```text
Setting pipeline to PAUSED ...
Failed to set pipeline to PAUSED.
```

当时终端环境为：

```text
XDG_SESSION_TYPE=tty
DISPLAY=
WAYLAND_DISPLAY=
```

而实际桌面由 Xorg `:0` 提供，并由 x11vnc 抓取。

因此本次不再使用 `waylandsink`，而采用适合 X11 的：

```text
ximagesink
```

并显式设置：

```bash
export DISPLAY=:0
export XAUTHORITY=/run/user/1000/gdm/Xauthority
```

---

## 8. 一条命令快速重新打开摄像头

以后 VNC 已经连接成功时，可以直接执行：

```bash
export DISPLAY=:0
export XAUTHORITY=/run/user/1000/gdm/Xauthority
gst-launch-1.0 v4l2src device=/dev/video11 ! \
video/x-raw,format=NV12,width=640,height=480,framerate=30/1 ! \
videoconvert ! ximagesink sync=false
```

---

## 9. 与现有 YOLO/OpenCV 程序的关系

现有 `main_thread_camera.cpp` 使用的摄像头输入管道为：

```text
v4l2src device=/dev/video11
→ NV12 640×480@30
→ videoconvert
→ appsink
→ OpenCV VideoCapture
```

最终通过：

```cpp
cv::imshow("YOLOv5 Object Detection", origin_img);
cv::waitKey(1);
```

显示检测画面。

因此以后从 SSH / 串口终端启动该 YOLO 程序时，也建议先设置：

```bash
export DISPLAY=:0
export XAUTHORITY=/run/user/1000/gdm/Xauthority
```

否则即使摄像头采集和 RKNN 推理正常，`cv::imshow()` 仍可能无法连接到
VNC 所共享的 X11 桌面。

---

## 10. 摄像头排障速查

### 确认摄像头节点

```bash
v4l2-ctl --list-devices
```

### 查看 `/dev/video11` 支持的格式

```bash
v4l2-ctl -d /dev/video11 --list-formats-ext
```

当前已经确认支持：

```text
NV12
```

以及 32×32 到 4224×3136 的步进分辨率范围。

### 只采集，不显示

```bash
gst-launch-1.0 -v v4l2src device=/dev/video11 num-buffers=30 ! \
video/x-raw,format=NV12,width=640,height=480,framerate=30/1 ! \
fakesink
```

### 拍照

```bash
gst-launch-1.0 -v v4l2src device=/dev/video11 num-buffers=1 ! \
video/x-raw,format=NV12,width=640,height=480 ! \
mppjpegenc ! filesink location=$HOME/ov13855_test.jpg
```

### VNC 实时显示

```bash
export DISPLAY=:0
export XAUTHORITY=/run/user/1000/gdm/Xauthority

gst-launch-1.0 v4l2src device=/dev/video11 ! \
video/x-raw,format=NV12,width=640,height=480,framerate=30/1 ! \
videoconvert ! ximagesink sync=false
```

### 检查 X11

```bash
ls -l /tmp/.X11-unix/
xdpyinfo -display :0 | head
```

### 检查 x11vnc

```bash
ps -ef | grep x11vnc | grep -v grep
ss -lntp | grep 5903
```
