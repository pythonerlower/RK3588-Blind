# VNC-start.md

# RK3588 / ELF2 开启 VNC 记录

## 1. 当前板卡 VNC 配置

当前 RK3588 / ELF2 使用：

- 板卡 IP：`192.168.137.232`
- 图形桌面：Xorg `:0`
- VNC Server：`x11vnc`
- VNC 端口：`5903`
- VNC 密码文件：`~/.vnc/passwd`
- VNC 密码：`elf`
- Xorg 认证文件：`/run/user/1000/gdm/Xauthority`

Windows / MobaXterm 连接参数：

```text
Remote hostname / IP: 192.168.137.232
Port:                 5903
```

---

## 2. 每次启动后手动开启 VNC

如果没有配置开机自启动，那么 **RK3588 每次重启后，都需要重新启动 `x11vnc`**。

先确认板卡 IP：

```bash
hostname -I
```

正常应看到：

```text
192.168.137.232
```

确认 Xorg 桌面已经启动：

```bash
ls -l /tmp/.X11-unix/
```

正常应存在：

```text
X0
```

然后启动 VNC：

```bash
nohup x11vnc \
  -display :0 \
  -auth /run/user/1000/gdm/Xauthority \
  -rfbauth ~/.vnc/passwd \
  -rfbport 5903 \
  -forever \
  -shared \
  > ~/x11vnc.log 2>&1 &
```

正常启动后应看到类似：

```text
Listening for VNC connections on TCP port 5903
The VNC desktop is: elf2-desktop:3
PORT=5903
```

此时不要关闭这个终端，也不要按 `Ctrl+C`，否则前台运行的 `x11vnc` 会退出。

---

## 3. Windows 端确认 VNC 是否已经启动

在 Windows PowerShell 中执行：

```powershell
ping 192.168.137.232
```

若网络正常，再检查 VNC 端口：

```powershell
Test-NetConnection 192.168.137.232 -Port 5903
```

正常应看到：

```text
PingSucceeded    : True
TcpTestSucceeded : True
```

如果：

```text
PingSucceeded    : True
TcpTestSucceeded : False
```

说明：

- Windows 到 RK3588 的网络正常；
- 但是 RK3588 的 `5903` 端口没有监听；
- 大概率是 `x11vnc` 没有启动。

---

## 4. RK3588 端检查 VNC 状态

检查 `5903` 是否监听：

```bash
ss -lntp | grep 5903
```

检查 `x11vnc` 进程：

```bash
ps -ef | grep x11vnc | grep -v grep
```

检查是否安装了 `x11vnc`：

```bash
which x11vnc
```

当前板卡正常路径为：

```text
/usr/bin/x11vnc
```

---

## 5. 如果 `DISPLAY` 是空的

通过普通终端 / SSH 登录后执行：

```bash
echo $DISPLAY
```

有时会没有输出，这是正常现象，并不代表图形桌面没有启动。

可以使用：

```bash
ps -ef | grep -E 'Xorg|Xwayland' | grep -v grep
```

确认 Xorg。

当前 ELF2 正常情况类似：

```text
/usr/lib/xorg/Xorg ... -auth /run/user/1000/gdm/Xauthority ...
```

再检查：

```bash
ls -l /tmp/.X11-unix/
```

如果存在：

```text
X0
```

说明当前图形桌面就是：

```text
:0
```

所以 VNC 启动参数使用：

```bash
-display :0
```

---

# 6. 推荐：配置开机自动启动 VNC

如果不想每次 RK3588 重启后手动运行 `x11vnc`，可以创建 systemd 服务。

> 下面操作只需要配置一次。

创建服务文件：

```bash
sudo nano /etc/systemd/system/x11vnc.service
```

填入：

```ini
[Unit]
Description=x11vnc VNC Server for ELF2
After=display-manager.service graphical.target
Wants=display-manager.service

[Service]
Type=simple
User=elf
Environment=HOME=/home/elf

ExecStartPre=/bin/sh -c 'until [ -S /tmp/.X11-unix/X0 ] && [ -f /run/user/1000/gdm/Xauthority ]; do sleep 2; done'

ExecStart=/usr/bin/x11vnc \
    -display :0 \
    -auth /run/user/1000/gdm/Xauthority \
    -rfbauth /home/elf/.vnc/passwd \
    -rfbport 5903 \
    -forever \
    -shared

Restart=on-failure
RestartSec=3

[Install]
WantedBy=graphical.target
```

保存后执行：

```bash
sudo systemctl daemon-reload
```

启用开机自启动：

```bash
sudo systemctl enable x11vnc.service
```

立即启动：

```bash
sudo systemctl start x11vnc.service
```

检查状态：

```bash
systemctl status x11vnc.service
```

检查端口：

```bash
ss -lntp | grep 5903
```

如果状态正常，之后 RK3588 重启：

```bash
sudo reboot
```

重启完成后，Windows 端直接测试：

```powershell
Test-NetConnection 192.168.137.232 -Port 5903
```

若：

```text
TcpTestSucceeded : True
```

说明 VNC 已经随系统自动启动，以后通常不需要再手动运行 `x11vnc`。

---

## 7. systemd 常用维护命令

查看状态：

```bash
systemctl status x11vnc.service
```

手动启动：

```bash
sudo systemctl start x11vnc.service
```

停止：

```bash
sudo systemctl stop x11vnc.service
```

重启服务：

```bash
sudo systemctl restart x11vnc.service
```

查看日志：

```bash
journalctl -u x11vnc.service -n 100 --no-pager
```

实时查看日志：

```bash
journalctl -u x11vnc.service -f
```

取消开机自启动：

```bash
sudo systemctl disable x11vnc.service
```

---

# 8. 本次故障的判断逻辑

本次故障表现：

```text
MobaXterm:
Cannot reach host 192.168.137.232 on port 5903
```

Windows 检查：

```text
PingSucceeded    : True
TcpTestSucceeded : False
```

RK3588 检查：

```bash
ss -lntp | grep -E '590[0-9]'
```

没有任何输出。

同时：

```bash
which x11vnc
```

返回：

```text
/usr/bin/x11vnc
```

因此可以判断：

```text
Windows 与 RK3588 网络正常
        ↓
RK3588 IP 正确
        ↓
5903 没有监听
        ↓
x11vnc 已安装，但没有运行
        ↓
手动启动 x11vnc
        ↓
5903 开始监听
        ↓
MobaXterm VNC 恢复正常
```

---

# 9. 最简启动备忘

如果以后只是临时启动 VNC，直接执行：

```bash
x11vnc \
  -display :0 \
  -auth /run/user/1000/gdm/Xauthority \
  -rfbauth ~/.vnc/passwd \
  -rfbport 5903 \
  -forever \
  -shared
```

Windows 连接：

```text
192.168.137.232:5903
```

如果已经配置并启用了 `x11vnc.service`，则重启后通常无需再执行上述命令。
