"""启动入口：python3 -m mossd"""
import logging
import os

import uvicorn

from . import config as config_mod
from .engine import Engine
from .server import create_app
from .tasks import jobs


def main():
    logging.basicConfig(level=logging.INFO,
                        format="%(asctime)s %(levelname)s %(name)s: %(message)s")
    cfg = config_mod.load_config()
    config_mod.save_config(cfg)
    engine = Engine(cfg, lambda: config_mod.save_config(cfg))
    jobs.bind(engine)
    app = create_app(engine)
    host = os.environ.get("MOSS_BOX_HOST", "0.0.0.0")
    port = int(os.environ.get("MOSS_BOX_PORT", "18861"))
    # ★ 关掉 uvicorn 的 WebSocket keepalive ping（默认 20s 发 ping、20s 内不回 pong 就断）：
    #   设备端 ArduinoWebsockets 在忙时可能漏回 pong → 服务器每 20s 把连接掐掉（之前“断线重连”
    #   的时长都是 20s 的整数倍）。在线判定靠帧/ack 和 ack 看门狗，不依赖 ws ping。
    uvicorn.run(app, host=host, port=port, log_level="info",
                ws_ping_interval=None, ws_ping_timeout=None)


if __name__ == "__main__":
    main()
