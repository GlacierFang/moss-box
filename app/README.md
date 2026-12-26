# 景盒 · moss-box 控制端（uni-app / Vue2）

微缩气象景盒（moss-box）的手机控制端。**纯控制端**：只管灯光与状态，不做内容管理。

## 功能

- 当前画面预览（半透明遮罩，点一下全亮）+ 状态条（在线 / 固件版本 / 天气时段）
- 灯光模式：画面吸色 / 白光主灯 / 关闭（6 颗一起切）
- 白光亮度、吸色平滑
- 白光作息：开灯时间、关灯时间、缓亮分钟、缓暗分钟
- 一键息屏 / 恢复

## 入口自动切换（不用手填地址）

| 通道 | 地址 |
|---|---|
| 局域网 | `http://<Pi局域网IP>:18861/admin` |
| 公网 | `https://ruohan.site/moss-box` |

启动时并发探测两个通道，谁先通用谁；请求失败自动换另一条重试。
连上后通过 `/api/netinfo` 取回服务器**当前的局域网 IP**（DHCP 会变）存本地，下次启动直接走新地址。

## 后端依赖

- 服务端仓库：`GlacierFang/moss-box`（`mossd/server.py`）
- 新增接口：`GET /admin/api/netinfo` → `{lan_ip, port, public_base}`
- 其余全部复用既有接口：`/api/state`、`/api/config`（PUT）、`/api/runtime`、`/api/preview.jpg`

## 打包（需要你在 Windows 上做）

1. HBuilderX → 文件 → 打开目录 → 选 `app/`；
2. 首次打开会提示创建 uni-app 项目 / 申请 AppID（用你自己的账号）；
3. 发行 → 原生 App-云打包 → 选 **Android(apk)** → 打包；
4. 产物在 `unpackage/release/` 下，取 apk 安装到手机。

图标已在 `static/icons/`（含 Android 各密度与自适应图标前景/背景），`manifest.json` 里已配好；
应用名「景盒」，副标题「微缩气象景盒 · 控制端」在页面头部。

## 注意

- **不做 iOS、不上应用商店**，只出 Android apk 直装。
- 不加鉴权（自用；地址不外传）。
- 改动服务端接口前先看 `moss-box` 仓库的 `mossd/server.py`。
