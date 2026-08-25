# Baseline model metadata

- 文件：`reference/threadcamera_end/weight/rk3588/yolov5s.rknn`
- 大小：9,854,145 bytes
- SHA256：`a732adf0441b6ab01a6323ccd8c0fecff8a7f4c643b523ca1b67c1ba23557142`
- RKNN compiler：`1.6.0+81f21f4d`，compiler version `1.6.0`，构建标识
  `585b3edcf@2023-12-11T07:56:14`（从模型内嵌字符串提取）
- target：RK3588
- 输入：`1x3x640x640`，模型原始 dtype `float32`，运行输入为 RGB UINT8
- 输出：INT8 NCHW，`1x255x80x80`、`1x255x40x40`、`1x255x20x20`
- 量化：asymmetric，三个输出在 ELF2 Runtime 查询均为 `zp=-128`、
  `scale=0.00392157`
- ELF2 Runtime：API `1.5.1b22`，driver `0.9.6`
- 激活证据：最终 profile 含 57 个 `ConvExSwish`
- 原始 convert/build 控制台日志：**UNVERIFIED（上游预编译模型未附带）**
