# 微缩气象景盒 moss-box

![固件构建](https://github.com/GlacierFang/moss-box/actions/workflows/firmware-build.yml/badge.svg)
![服务端测试](https://github.com/GlacierFang/moss-box/actions/workflows/backend-test.yml/badge.svg)
![PlatformIO](https://img.shields.io/badge/firmware-PlatformIO%20ESP32--C3-orange?logo=platformio)
![Python](https://img.shields.io/badge/server-Python%203.9%2B-blue?logo=python)
![License](https://img.shields.io/badge/license-see%20LICENSE-lightgrey)

> 10×10×10 cm 活体苔藓微景观 + 实时天气动态光影桌面摆件。
> **瘦终端 + 集中式服务端**：设备只负责显示与灯光，所有天气、素材、编排决策都在服务端。

![语言](https://img.shields.io/badge/docs-%E4%B8%AD%E6%96%87-informational)

---

## 目录

- [这是什么](#这是什么)
- [硬件](#硬件)
- [快速开始](#快速开始)
- [后台能干什么](#后台能干什么)
- [设备协议](#设备协议)
- [项目结构](#项目结构)
- [开发](#开发)
- [路线图](#路线图)
- [文档](#文档)
- [贡献](#贡献)
- [许可证](#许可证)

## 这是什么

一个摆在桌上的**微缩气象景盒**：里面是活体苔藓微景观，外面是 2.4 英寸彩屏 + 6 颗 WS2812 灯珠。
它把**今天的天气和此刻的时段**变成眼前的画面与灯光——

- 晴天白天：明亮蓝天白云，暖白光；
- 阴天傍晚：灰调压暗，苔藓上一点冷光；
- 雨天夜里：雨滴流过屏幕，只留一点微光；
- 雪天清晨：冷白漫射，慢慢亮起来。

**设计取舍**：设备端（ESP32-C3）不做业务决策、不解码视频流，只做三件事——显示画面、点亮灯珠、接收按键；
天气获取、素材管理、帧推流、灯珠编排、白光作息全在服务端（树莓派）。这样素材可以随时换，逻辑可以随时改，设备只管执行。

## 硬件

| 器件 | 型号 | 备注 |
|---|---|---|
| 主控 | ESP32-C3 SuperMini | 160MHz，400KB SRAM |
| 屏幕 | 2.4" ST7789V 240×320 | SPI，LovyanGFX 驱动 |
| 灯珠 | 6 × WS2812 | 屏幕背面横排 |
| 按键 | 1 × 微动 | 短按/双击/长按/长按 5 秒进设置 |
| 供电 | USB-C 5V | 建议独立供电，避免 Wi-Fi 发射时压降 |

**引脚定义**（见 `firmware/src/config.h`）

| 功能 | GPIO |
|---|---|
| 屏 SCL / SDA | 4 / 6 |
| 屏 DC / CS / RST | 5 / 7 / 10 |
| 屏背光 PWM | 3 |
| 灯珠数据 | 1 |
| 按键 | 0 |

屏幕旋转、反色、色彩序、灯珠色序与亮度**都可以在设备自己的网页里改**（见下文「设备设置」），不需要重新编译固件。

## 快速开始

### 1. 跑服务端

```bash
git clone https://github.com/GlacierFang/moss-box.git
cd moss-box
pip install starlette uvicorn pillow websockets
export PYTHONPATH=$PWD
python3 -m mossd                 # 默认监听 0.0.0.0:18861
```

需要系统里有 `ffmpeg`（用于抽帧转码）。
打开 `http://<服务器IP>:18861/admin/` 就是 Web 后台。

### 2. 烧录固件

仓库 Actions 会自动编译固件：

1. 打开 [Actions](https://github.com/GlacierFang/moss-box/actions/workflows/firmware-build.yml)，
2. 找到最新一次绿色构建，下载 artifact **`moss-box-firmware-bin`**（内含 `firmware.bin`）；
3. 用 **乐鑫 Flash Download Tool**（Windows GUI）烧录 `firmware.bin`（地址 `0x0`）。

也可以本地编译（需要 PlatformIO）：

```bash
cd firmware
pio run -e esp32-c3-devkitm-1
```

### 3. 设备配网

1. 设备通电，屏幕显示热点名 `moss-box-setup-XXXX`；
2. 手机连这个热点（无密码；若要求输入则填 `mossbox`）；
3. 浏览器打开 `http://192.168.4.1`；
4. 选 2.4G 热点、填密码，**服务器地址**填运行服务端的机器 `IP:端口`（默认 `192.168.31.193:18861`）；
5. 「保存并重启」。后台右上角应变为「设备在线」。

### 4. 设备设置（可选）

按住按键 **5 秒** 重新进入设置模式 → 手机连热点 → `http://192.168.4.1` → 「显示与灯珠设置」，
可改：屏幕旋转 / 反色 / RGB-BGR / 灯珠色序 GRB-RGB / 灯珠亮度；保存后设备重启生效；
也能「恢复出厂设置」。**硬件差异不需要重新烧固件。**

## 后台能干什么

- **控制台**：实时画面预览、6 颗灯珠的实时颜色、设备在线状态与固件版本、一键息屏、模式切换；
- **素材库**：上传自定义主题（自动转码）、输出帧率调节（8–30fps，默认 15）、转码任务状态；
- **灯光编排**：每颗灯珠选角色（画面吸色 / 白光主灯 / 固定色 / 关闭）、吸色分区、吸色平滑与鲜艳度、白光颜色与亮度；
- **作息与地区**：城市与经纬度、天气自动刷新周期、苔藓白光开灯时段与缓亮缓暗、夜间压暗策略；
- 天气素材池是**固定的一套**（6 类天气 × 4 时段 = 24 槽），后台不展示也不调整，只按天气与时段自动选片。

## 设备协议

设备作为 WebSocket 客户端连 `ws://<host>:18861/device`。

**下行（服务端 → 设备，Binary）**

```
[1B 背光 0-255][18B 6×RGB][JPEG 320×240]
```

恰好 19 字节时表示「只更新灯光，不重绘画面」。

**上行（设备 → 服务端，Text）**

```json
{"event": "hello", "fw": "0.1.4"}      // 连上后自报固件版本
{"event": "ack"}                        // 画完一帧才 ack，服务端据此背压
{"event": "button", "action": "single_click"}
```

`action` 取值：`single_click` / `double_click` / `long_press`。

**背压与丢帧**：服务端在收到 ack 前不发下一帧，中间帧直接丢弃（只保留最新画面），看门狗 3 秒；
设备端忙时也会主动丢弃新帧，避免覆盖正在解码的帧。

**帧率**：素材内容固定 20fps 转码一次，**输出帧率后台可调**（8–30fps）——两者解耦，调帧率不用重新转码。

## 项目结构

```
moss-box/
├── mossd/                 # 服务端（Starlette + uvicorn + Pillow + ffmpeg）
│   ├── config.py          # 默认配置 + data/config.json 持久化（原子写）
│   ├── weather.py         # Open-Meteo 天气、WMO 分类、晨/昼/昏/夜
│   ├── media.py           # ffmpeg 抽帧 → 320×240 JPEG + 每帧 10 区灯色索引
│   ├── engine.py          # 选片、帧定位、灯珠混色/阻尼、白光作息、推流背压
│   ├── tasks.py           # 后台转码任务（线程池）
│   ├── server.py          # /device(WebSocket) + /admin 静态页 + /admin/api/*
│   └── static/admin/      # 单页后台（原生 HTML/CSS/JS）
├── firmware/              # 设备固件（PlatformIO + Arduino）
│   ├── src/
│   │   ├── config.h       # 引脚、协议常量、内置出厂默认配置
│   │   ├── settings.*     # NVS 运行时设置（覆盖内置默认）
│   │   ├── display.*      # LovyanGFX ST7789 + 背光 PWM
│   │   ├── leds.*         # WS2812 ×6（按变化刷新）
│   │   ├── button.*       # 消抖 + 单击/双击/长按/长按 5s
│   │   ├── provision.*    # SoftAP 配网页（一页一保存：Wi-Fi + 显示/灯珠）+ DNS 劫持
│   │   ├── net.*          # WebSocket 收发、忙时丢帧、握手
│   │   └── main.cpp       # 上电流程、看门狗、主循环
│   └── platformio.ini
├── app/                   # 手机控制端「景盒」（uni-app / Vue2，HBuilderX 云打包出 Android apk）
├── tools/                 # import_assets.py / mock_device.py / retranscode.py
├── tests/                 # 纯函数单测：python3 tests/test_core.py
├── assets/                # 天气 24 槽 + 自定义主题 MP4（成品素材不入库）
├── data/                  # 运行时数据：配置、帧缓存、缩略图（不入库）
├── doc/                   # 项目与固件设计文档
├── .github/               # CI、Issue/PR 模板
└── start-mossd.sh         # 生产启动脚本
```

## 开发

```bash
export PYTHONPATH=$PWD
python3 tests/test_core.py                    # 单测（纯函数，无需起服务）
python3 tools/mock_device.py --seconds 3      # 假设备连上来验收
python3 tools/mock_device.py --seconds 1 --click single_click
python3 tools/retranscode.py                  # 按内容帧率重转码全部素材
cd firmware && pio run                        # 编译固件
```

CI：

- **固件构建**（`firmware-build.yml`）：push `main` 且 `firmware/**` 变更时编译，产出 `firmware.bin` artifact；
- **服务端测试**（`backend-test.yml`）：push / PR 时跑纯函数单测。

## 路线图

- [x] 服务端后台：天气、素材库、转码管线、推流、灯珠编排、白光作息
- [x] 设备固件：配网、WebSocket 收帧、显示、灯珠、按键、背压
- [x] 固件 0.1.3：内置默认配置 + 设备端可现场改显示/灯珠参数
- [ ] 上机校准：屏幕方向/反色/色彩序、灯珠色序与亮度、吸色分区映射
- [ ] 帧率实测：15fps 在 C3 上的真实流畅度与掉帧情况

## 文档

- [`doc/微缩气象景盒项目文档.md`](doc/微缩气象景盒项目文档.md) —— **原始项目文档（历史需求存档，保留原样不做修改）**
- [`doc/固件设计.md`](doc/固件设计.md) —— 固件决策与协议（持续更新）

## 贡献

欢迎提交 Issue 与 PR，细节见 [CONTRIBUTING.md](CONTRIBUTING.md)。
提交 PR 前请确保 `python3 tests/test_core.py` 通过；改了 `firmware/` 请说明是否需要重新烧录。

## 许可证

见 [LICENSE](LICENSE)。素材成品（`assets/*.mp4`）不随仓库分发。
