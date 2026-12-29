# moss-box 固件（ESP32-C3）

## 0.2.0：整体迁到 ESP-IDF

上一版（0.1.x）是用 **Arduino 框架** 写的，配网那一层的坑全在 Arduino 的 Wi-Fi 封装里：

- `WiFi.disconnect(true)` 在 core 3.x 里是 `STA.end()` —— 不是「断开连接」，是**把 STA 接口拆掉**；
- `WebsocketsClient::available()` 的真实含义是「连接开着且收缓冲里有字节」，不是「是否在线」，
  拿它判断在线会导致连接被反复判死、每秒重连、ack 全丢；
- `platformio.ini` 里 `platform = espressif32` 没锁版本，CI 随时可能拿到不同的 core/IDF。

现在改成和 `ai-agent-pet` 同构的**纯 ESP-IDF 工程**：

- 只用 `esp_wifi_*` 原生 API，Wi-Fi 模式一次设定（`WIFI_MODE_APSTA`），之后只切 config；
- 热点 **WPA2 加密**，密码由 MAC 派生并**显示在设备屏幕上**（开放网络很多手机根本不显示）；
- `/scan` 一次请求同步返回列表，扫描期间不动 STA（动了射频就离开 home channel，手机会掉线）；
- 带 **captive portal + 迷你 DNS**，手机连上热点自动弹配网页；
- 联网失败走 `WIFI_EVENT_STA_DISCONNECTED` 事件 + 退避重试，**失败 30 次才回落配网**，
  而且**凭据不清**（连不上只是暂时失败，不该逼用户重新配网）；
- 拿到 IP 用 `IP_EVENT_STA_GOT_IP` + 信号量；
- 屏幕旋转/反色/色彩序**运行时**可改（自己实现 ST7789 驱动，直接发 MADCTL）。

## 构建

CI（`.github/workflows/firmware-build.yml`）用 **ESP-IDF v5.5 + esp32c3 目标**编译：

```bash
cd firmware
idf.py set-target esp32c3
idf.py build
ninja -C build merge-bin      # 整片镜像 build/merged-binary.bin
```

产物：`build/merged-binary.bin`（烧录地址 **0x0**，含 bootloader + 分区表 + app）。

## 烧录

乐鑫 Flash Download Tool：

- 选 `merged-binary.bin`，地址 `0x0`；
- **取消勾选「擦除全部 Flash」** —— 勾着的话 NVS（Wi-Fi 凭据 + 显示/灯珠设置）会被清掉，
  每次烧完都要重新配网；
- 勾「Reset」烧完自动复位，或手动按一下 EN。

## 分区表

| 分区 | 偏移 | 说明 |
|---|---|---|
| nvs | 0x9000 | Wi-Fi 凭据 + 显示/灯珠设置（namespace `mossbox`） |
| factory | 0x20000 | 应用 |

## 配网交互

1. 设备上电：NVS 里有凭据 → 直接连 Wi-Fi；没有 → 起热点；
2. 热点名 `moss-box-setup-XXXX`、**密码显示在屏幕上**（屏幕第一行 SSID、第二行 PASS）；
3. 手机连上热点 → 浏览器自动弹配网页（打不开就手动访问 `http://192.168.4.1`）；
4. 选 Wi-Fi、填密码、填后台地址（`IP:端口`，端口不写用默认 18861）→ 保存 → 设备重启并连接。

长按设备按键 **5 秒** = 清掉 Wi-Fi 凭据并重新配网（主动改 Wi-Fi 的唯一入口）。
