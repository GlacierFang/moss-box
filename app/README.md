# 景盒 · moss-box 控制端（uni-app / Vue2）

微缩气象景盒（moss-box）的手机控制端，**原生页面**。

## 功能（对齐后台「灯光编排」「作息与地区」两个页签 + 一键息屏）

**灯光编排**
- 6 颗灯珠（0–5）逐颗设角色：`白光` / `固定色`（每颗自选 RGB 颜色）/ `吸色`（选画面分区，10 个 zone）/ `关`
- 全局参数：吸色平滑、颜色鲜艳度、氛围灯最高亮度、白光主灯亮度、白光主灯颜色

**作息与地区**
- 地区：搜城市（Open-Meteo geocode）→ 选中即切换并刷新天气；显示当前地区与坐标
- 白光作息：开灯、关灯、缓亮（分）、缓暗（分）
- 夜间压暗策略：起止时间、背光比例、氛围倍率、深夜自动息屏

**一键息屏**：顶部开关（`runtime.muted`）

**不做**：画面预览、媒体 / 自定义主题管理。

## 入口自动切换（不用手填地址）

| 通道 | 地址 |
|---|---|
| 局域网 | `http://<Pi局域网IP>:18861/admin` |
| 公网 | `https://ruohan.site/moss-box` |

启动时并发探测两个通道，谁先通用谁；请求失败自动换另一条重试。
连上后通过 `/api/netinfo` 取回服务器**当前的局域网 IP**（DHCP 会变）存本地，下次启动直接走新地址。

## 后端依赖

- 服务端仓库：`GlacierFang/moss-box`（`mossd/server.py`）
- 接口全部复用后台既有接口：`/api/state`、`/api/config`（GET/PUT）、`/api/runtime`（POST）、`/weather/geocode`、`/weather/refresh`、`/api/netinfo`

## 打包（需要你在 Windows 上做）

1. HBuilderX → 文件 → 打开目录 → 选 `app/`；
2. 发行 → 原生 App-云打包 → 选 **Android(apk)** → 打包；
3. 产物在 `unpackage/release/`（不入库），取 apk 安装。

## 注意

- **不做 iOS、不上应用商店**，只出 Android apk 直装。
- 不加鉴权（自用；地址不外传）。
- 服务端接口以 `mossd/server.py` 为准。
