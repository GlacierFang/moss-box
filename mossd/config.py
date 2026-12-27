"""配置：默认值 + data/config.json 持久化（原子写）。"""
import copy
import json
import os
import tempfile
import time
from pathlib import Path

BASE = Path(__file__).resolve().parent.parent
DATA = Path(os.environ.get("MOSS_BOX_DATA", str(BASE / "data")))
ASSETS = Path(os.environ.get("MOSS_BOX_ASSETS", str(BASE.parent.parent / "moss-box" / "assets")))
CONFIG_PATH = DATA / "config.json"

WEATHER_CATEGORIES = ["sunny", "cloudy", "overcast", "rain", "storm", "snow"]
PERIODS = ["dawn", "day", "dusk", "night"]
ZONES = ["strip0", "strip1", "strip2", "strip3", "strip4", "strip5",
         "left", "center", "right", "top"]

DEFAULTS = {
    "location": {"name": "北京", "lat": 39.9042, "lon": 116.4074, "timezone": "Asia/Shanghai"},
    "weather": {"refresh_min": 15},
    "runtime": {"mode": "weather", "custom_index": 0, "muted": False},
    "lamps": {
        "roles": [
            {"type": "ambient", "zone": "strip0"},
            {"type": "ambient", "zone": "strip1"},
            {"type": "ambient", "zone": "strip2"},
            {"type": "ambient", "zone": "strip3"},
            {"type": "ambient", "zone": "strip4"},
            {"type": "ambient", "zone": "strip5"},
        ],
        "damping": 0.12,
        "saturation": 1.0,
        "brightness_max": 255,
        "white_color": [255, 220, 170],
        "white_brightness": 255,
        "white": {"start": "07:00", "end": "22:00", "fade_in_min": 15, "fade_out_min": 15},
        "night": {"start": "23:00", "end": "07:00", "screen_scale": 0.4,
                  "ambient_scale": 0.6, "screen_off": False},
    },
    "device": {
        "rot": 1,            # 屏幕旋转 0..3（90° 的倍数）
        "invert": 0,         # 屏幕反色 0/1
        "rgb_order": 0,      # 0=RGB 1=BGR（红蓝互换）
        "led_order": "GRB",  # 灯珠色序 GRB / RGB
        "led_brightness": 200,
    },
    "media": {
        "fps": 15,       # 输出帧率（后台可调）；素材内容帧率见 media.CONTENT_FPS
        "weather": {},   # slot -> {file, frames, fps, thumb, title}（固定 24 槽，不在后台编辑）
        "custom": [],    # [{id, name, file, frames, fps, thumb}]
    },
}


def _merge(base, override):
    if isinstance(base, dict) and isinstance(override, dict):
        out = copy.deepcopy(base)
        for k, v in override.items():
            out[k] = _merge(out.get(k), v) if k in out else copy.deepcopy(v)
        return out
    return copy.deepcopy(override)


def atomic_write_json(path, data):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=str(path.parent), suffix=".tmp")
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            json.dump(data, f, ensure_ascii=False, indent=2)
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)


def load_config():
    DATA.mkdir(parents=True, exist_ok=True)
    (DATA / "media").mkdir(exist_ok=True)
    (DATA / "jobs").mkdir(exist_ok=True)
    cfg = copy.deepcopy(DEFAULTS)
    if CONFIG_PATH.exists():
        try:
            with open(CONFIG_PATH, encoding="utf-8") as f:
                cfg = _merge(cfg, json.load(f))
        except (json.JSONDecodeError, OSError):
            pass
    cfg.setdefault("weather_cache", {})
    return cfg


def save_config(cfg):
    # 每次落盘 rev+1：后台页与 App 靠它判断配置被另一端改过，及时重读
    try:
        cfg["rev"] = int(cfg.get("rev") or 0) + 1
    except (TypeError, ValueError):
        cfg["rev"] = 1
    atomic_write_json(CONFIG_PATH, cfg)


def now_ts():
    return time.time()
