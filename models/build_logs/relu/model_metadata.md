# ReLU candidate model metadata

- 文件：`reference/threadcamera_end/weight/rk3588/yolov5s_relu.rknn`
- 大小：8,485,569 bytes
- SHA256：`638e61e5753b70cc2ee72e5d18ed4dd3767877903a0664710d6d1007e0b42424`
- RKNN compiler：`1.6.0+81f21f4d`，compiler version `1.6.0`，构建标识
  `585b3edcf@2023-12-11T07:56:14`（从模型内嵌字符串提取）
- target：RK3588
- 输入：`1x3x640x640`，模型原始 dtype `float32`，运行输入为 RGB UINT8
- 输出：INT8 NCHW，`1x255x80x80`、`1x255x40x40`、`1x255x20x20`
- 量化：asymmetric，三个输出在 ELF2 Runtime 查询均为 `zp=-128`、
  `scale=0.00392157`
- ELF2 Runtime：API `1.5.1b22`，driver `0.9.6`
- 激活证据：最终 profile 含 50 个 `ConvRelu` 和 7 个 `ConvReluAdd`
- 来源：Phase0 参考工程随附的预编译候选；精确上游 commit **UNVERIFIED**
- 原始 convert/build 控制台日志：**UNVERIFIED（上游预编译模型未附带）**
