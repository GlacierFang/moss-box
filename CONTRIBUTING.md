# 贡献指南

感谢你愿意为 moss-box 出力。这个项目由「瘦终端 + 集中式服务端」的架构构成，改动通常落在服务端或固件两侧之一。

## 开发环境

- 服务端：Python 3.9+、`starlette`、`uvicorn`、`pillow`、`websockets`、系统 `ffmpeg`
- 固件：PlatformIO、`esp32-c3-devkitm-1`、Arduino 框架

```bash
pip install starlette uvicorn pillow websockets
export PYTHONPATH=$PWD
python3 tests/test_core.py
cd firmware && pio run
```

## 分支与提交

- 从 `main` 切特性分支：`feat/xxx`、`fix/xxx`、`docs/xxx`；
- 提交信息用中文或英文均可，一句话说清「改了什么、为什么」；
- 一次 PR 只做一件事，别把重构和功能混在一起。

## 提交前请确认

- `python3 tests/test_core.py` 全部通过；
- 改了 `mossd/`：确认 `/admin` 后台能正常打开、`/health` 返回 ok；
- 改了 `firmware/`：CI 能编过；**如果改了设备协议或灯珠/画面行为，请在 PR 里写明「需要重新烧录」**；
- 改了后台前端：顺手更新 `README.md` 或 `doc/` 里受影响的说明。

## 代码风格

- Python：4 空格缩进，函数与变量 `snake_case`，注释写「为什么」而不是「做了什么」；
- C++（固件）：2 空格缩进，`camelCase` 函数、`PascalCase` 类型，硬件相关常量集中在 `firmware/src/config.h`；
- 前端：原生 HTML/CSS/JS，不引入构建工具，不引入框架。

## 架构约定（改动时请守住）

- **服务端负责决策，设备只做执行**：不要把天气/素材/编排逻辑写进固件；
- **协议头固定 19 字节**：1 字节背光 + 6×RGB，帧尾是 320×240 JPEG；
- **背压靠 ack**：设备画完一帧才回 `ack`，服务端据此丢中间帧，别把推流改回无脑连发；
- **硬件差异走 NVS 运行时设置**：屏幕旋转/反色/色彩序、灯珠色序与亮度都应可在设备网页里改，不要写死成编译期宏；
- **帧率解耦**：素材内容帧率固定 20fps，输出帧率后台可调，不要为了改帧率重转码。

## Issue

- 报 bug：请用 [Bug 报告模板](.github/ISSUE_TEMPLATE/bug_report.md)，附上后台截图、固件版本（后台右上角会显示）与复现步骤；
- 提想法：用 [功能请求模板](.github/ISSUE_TEMPLATE/feature_request.md)。

## 许可

提交即表示同意你的贡献按仓库 [LICENSE](LICENSE) 授权。
