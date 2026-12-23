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
    uvicorn.run(app, host=host, port=port, log_level="info")


if __name__ == "__main__":
    main()
