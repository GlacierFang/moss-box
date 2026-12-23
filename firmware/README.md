# moss-box 固件（ESP32-C3）

PlatformIO + Arduino 框架。协议与行为见 `../doc/固件设计.md` 与 `../doc/微缩气象景盒项目文档.md`。

## 模块

- `src/config.h`：引脚 / 校准参数（ROTATION、INVERT、RGB_ORDER）/ 时序常量
- `src/display.*`：LovyanGFX ST7789V 240×320、JPEG 流式解码、背光 PWM
- `src/leds.*`：Adafruit_NeoPixel ×6（GPIO1）
- `src/button.*`：GPIO0 消抖；单击/双击/长按上报；按住 5s 进配网
- `src/provision.*`：SoftAP + 配网页（`/scan` `/save` captive portal），NVS(`mossbox`) 存 ssid/pass/host/port
- `src/net.*`：ArduinoWebsockets 客户端，`ws://<host>:<port>/device`，1→5s 退避重连
- `src/main.cpp`：上电 → NVS → Wi-Fi → WS → 主循环（看门狗 / 按键 / 收帧）

## 配网

首次上电或连接失败 → 热点 `moss-box-setup-XXXX`，浏览器打开 `http://192.168.4.1` 填 Wi-Fi 与服务器 `IP:端口`（默认端口 18861）。之后运行时按住按键 ≥5s 可重新进入配网，配网中短按退出。

## 构建

本机无 PlatformIO 时由 GitHub Actions（`.github/workflows/firmware-build.yml`）在 push main 时编译，产物 `firmware.bin` artifact。烧录用乐鑫 Flash Download Tool。
