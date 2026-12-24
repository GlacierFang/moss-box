# 安全策略

## 支持版本

| 版本 | 支持 |
|---|---|
| 0.1.x | ✅ |

## 报告漏洞

发现安全问题请**不要**直接开公开 Issue，
请通过 GitHub 仓库的 [Security Advisories](https://github.com/GlacierFang/moss-box/security/advisories/new) 私下报告，
并附上复现步骤与影响范围，我们会尽快确认并修复。

## 部署注意

- 后台默认**无鉴权**，设计为仅在家庭局域网内使用；如需暴露到公网，请自行加反向代理鉴权与 TLS；
- 设备与后台之间是**明文 WebSocket**，请在可信网络内使用；
- 设备配网热点 `moss-box-setup-XXXX` 配网期间会劫持 DNS（ captive portal ），这是设计行为，配网完成后热点关闭。
