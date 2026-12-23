#!/usr/bin/env bash
# 微缩气象景盒服务端 —— 启动脚本（端口 18861，可被 PORT 覆盖）
set -euo pipefail
DIR=/mnt/openclaw/.openclaw/workspace/moss-box
cd "$DIR"
export PYTHONPATH=/mnt/openclaw/.openclaw/workspace/vendor:"$DIR"
export MOSS_BOX_PORT="${MOSS_BOX_PORT:-18861}"
export MOSS_BOX_HOST="${MOSS_BOX_HOST:-0.0.0.0}"
export PYTHONUNBUFFERED=1
exec /usr/bin/python3 -m mossd
