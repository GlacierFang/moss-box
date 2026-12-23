# 微缩气象景盒（moss-box）

10×10×10cm 活体苔藓微景观 + 实时天气动态光影桌面摆件：**瘦终端 + 集中式服务端**。

- 终端：ESP32-C3 SuperMini + 2.4" ST7789V 240×320 + 6× WS2812 + 单微动按键，不做本地业务逻辑与视频解码之外的决策。
- 服务端：树莓派上的 Starlette + uvicorn 服务（`mossd/`），负责 Open-Meteo 天气与时段、双素材池（天气 24 槽 + 自定义主题）、MP4 转码与取色索引、推帧、灯珠编排、白光作息与 Web 后台。

## 当前进度

- ✅ 服务端后台（18861）：天气/时段、素材库、转码管线、帧推流、灯珠编排、作息、Web 后台
- ⬜ 固件（ESP32-C3 / PlatformIO / Arduino / LovyanGFX / ArduinoWebsockets）——待做
- 详细说明见 `doc/` 与维护者的本机文档

## 目录结构

```
moss-box/
├── mossd/                 # 服务端（Starlette + uvicorn + Pillow + ffmpeg）
│   ├── config.py          # 默认配置与 data/config.json 持久化
│   ├── media.py           # ffmpeg 抽帧 -> 320×240 JPEG + 10 区灯色索引
│   ├── weather.py         # Open-Meteo / WMO 分类 / 晨昼昏夜
│   ├── engine.py          # 选片/降级、循环帧定位、灯珠混色、作息、按键状态机
│   ├── tasks.py           # 后台转码任务
│   ├── server.py          # /device WS + /admin 静态页 + /admin/api/*
│   └── static/admin/      # 单页后台
├── tools/                 # import_assets.py / mock_device.py
├── tests/                 # 纯函数单测（python3 tests/test_core.py）
├── assets/                # 天气 24 槽 + 自定义主题 MP4（不入库）
├── data/                  # 运行时数据（不入库）
├── doc/                   # 项目文档
└── start-mossd.sh
```

## 设备协议

- 下行 Binary：`1B 背光(0-255) + 18B(6×RGB) + JPEG(320×240)`；仅 19B 为纯灯光帧。
- 上行 Text：`{"event":"button","action":"single_click|double_click|long_press"}`
- 设备 websocket 客户端直连 `ws://<host>:18861/device`

## 本地运行

```bash
export PYTHONPATH=/mnt/openclaw/.openclaw/workspace/vendor:$PWD
ffmpeg ... # 需要系统 ffmpeg
python3 -m mossd            # 默认 0.0.0.0:18861
python3 tools/mock_device.py --seconds 3   # 假设备验收
python3 tests/test_core.py                 # 单测
```

依赖：Python 3.13、Starlette、uvicorn、websockets、Pillow、markdown-it-py、PyYAML、ffmpeg。
