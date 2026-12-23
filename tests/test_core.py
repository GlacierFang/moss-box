"""纯函数单测（无需启动服务）：python3 tests/test_core.py"""
import sys
from datetime import datetime
from pathlib import Path

BASE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(BASE))
sys.path.insert(0, "/mnt/openclaw/.openclaw/workspace/vendor")

from mossd import weather, engine as eng_mod  # noqa: E402
from mossd.config import DEFAULTS  # noqa: E402


def test_wmo():
    assert weather.wmo_category(0) == "sunny"
    assert weather.wmo_category(2) == "cloudy"
    assert weather.wmo_category(45) == "overcast"
    assert weather.wmo_category(53) == "rain"
    assert weather.wmo_category(82) == "rain"
    assert weather.wmo_category(95) == "storm"
    assert weather.wmo_category(86) == "snow"


def test_period():
    sr = datetime(2026, 12, 23, 7, 30)
    ss = datetime(2026, 12, 23, 16, 50)
    assert weather.period_at(datetime(2026, 12, 23, 7, 10), sr, ss) == "dawn"
    assert weather.period_at(datetime(2026, 12, 23, 8, 20), sr, ss) == "dawn"
    assert weather.period_at(datetime(2026, 12, 23, 12, 0), sr, ss) == "day"
    assert weather.period_at(datetime(2026, 12, 23, 16, 0), sr, ss) == "dusk"
    assert weather.period_at(datetime(2026, 12, 23, 17, 10), sr, ss) == "dusk"
    assert weather.period_at(datetime(2026, 12, 23, 23, 0), sr, ss) == "night"
    assert weather.period_at(datetime(2026, 12, 23, 3, 0), sr, ss) == "night"


def test_window():
    assert weather.in_window(23 * 60, 23 * 60, 7 * 60)
    assert weather.in_window(6 * 60, 23 * 60, 7 * 60)
    assert not weather.in_window(12 * 60, 23 * 60, 7 * 60)
    assert weather.in_window(8 * 60, 7 * 60, 22 * 60)


def make_engine():
    cfg = __import__("copy").deepcopy(DEFAULTS)
    return eng_mod.Engine(cfg, lambda: None)


def test_frame_positions():
    e = make_engine()
    seen = []
    orig = __import__("mossd.media", fromlist=["media"]).frame_bytes
    import mossd.media as media_mod
    def fake(mid, idx):
        seen.append(idx)
        return b"J"
    media_mod.frame_bytes = fake
    try:
        item = {"media_id": "m", "frames": 5, "fps": 10, "loop": "loop"}
        j, idx = e.frame_at(item, 0.0); assert idx == 0
        j, idx = e.frame_at(item, 0.45); assert idx == 4
        j, idx = e.frame_at(item, 0.5); assert idx == 0

        item2 = dict(item, loop="pingpong")
        assert e.frame_at(item2, 0.0)[1] == 0
        assert e.frame_at(item2, 0.4)[1] == 4
        assert e.frame_at(item2, 0.5)[1] == 3
        assert e.frame_at(item2, 0.7)[1] == 1

        item3 = dict(item, loop="crossfade", crossfade=0.2)  # c=2
        e._blend = lambda *a: b"B"
        assert e.frame_at(item3, 0.0)[1] == 0
        assert e.frame_at(item3, 0.4)[1] == 4
    finally:
        media_mod.frame_bytes = orig


def test_white_and_night():
    e = make_engine()
    e.cfg["lamps"]["white"] = {"start": "07:00", "end": "22:00",
                               "fade_in_min": 15, "fade_out_min": 15, "color": [255, 220, 170]}
    assert e.white_factor(datetime(2026, 1, 1, 3, 0)) == 0.0
    assert e.white_factor(datetime(2026, 1, 1, 12, 0)) == 1.0
    assert abs(e.white_factor(datetime(2026, 1, 1, 7, 0)) - 0.0) < 1e-6
    assert abs(e.white_factor(datetime(2026, 1, 1, 7, 7, 30)) - 0.5) < 1e-6
    assert abs(e.white_factor(datetime(2026, 1, 1, 21, 52, 30)) - 0.5) < 1e-6
    e.cfg["lamps"]["night"] = {"start": "23:00", "end": "07:00", "screen_scale": 0.4,
                                "ambient_scale": 0.6, "screen_off": False}
    assert e.night_active(datetime(2026, 1, 1, 23, 30))
    assert not e.night_active(datetime(2026, 1, 1, 12, 0))


def test_lamps():
    e = make_engine()
    e.cfg["lamps"]["damping"] = 0.0
    e.cfg["lamps"]["roles"] = [
        {"type": "white"}, {"type": "fixed", "color": [100, 50, 25]},
        {"type": "ambient", "zone": "strip0"}, {"type": "off"},
        {"type": "ambient", "zone": "left"}, {"type": "ambient", "zone": "top"},
    ]
    zones = bytes([200, 100, 50] * 10)
    bl, lamps = e.compute_lamps(zones, datetime(2026, 1, 1, 12, 0))
    assert bl == 255
    assert lamps[0] == (255, 220, 170)   # white, factor 1
    assert lamps[1] == (100, 50, 25)
    assert lamps[2] == (200, 100, 50)
    assert lamps[3] == (0, 0, 0)
    e.cfg["runtime"]["muted"] = True
    bl, lamps = e.compute_lamps(zones, datetime(2026, 1, 1, 12, 0))
    assert bl == 0
    assert lamps[0] == (255, 220, 170)   # white still on
    assert lamps[1] == (0, 0, 0)
    assert lamps[2] == (0, 0, 0)


def test_selection_fallback():
    e = make_engine()
    e.cfg["media"]["weather"] = {
        "rain_night": {"media_id": "rain_night", "frames": 10},
        "sunny_day": {"media_id": "sunny_day", "frames": 10},
    }
    e.cfg["weather_cache"] = {"code": 0, "sunrise": "2026-12-23T07:00",
                              "sunset": "2026-12-23T17:00"}
    k, it = e.selection(datetime(2026, 12, 23, 12, 0))
    assert k == "sunny_day"
    k, it = e.selection(datetime(2026, 12, 23, 23, 0))
    assert k == "sunny_day"  # 无 sunny_night → 同天气其他时段
    e.cfg["runtime"]["mode"] = "custom"
    e.cfg["media"]["custom"] = [{"id": "c1", "name": "测试", "media_id": "custom_c1", "frames": 10}]
    k, it = e.selection(datetime(2026, 12, 23, 12, 0))
    assert k == "custom:c1"


if __name__ == "__main__":
    fails = 0
    for name, fn in sorted(globals().items()):
        if name.startswith("test_") and callable(fn):
            try:
                fn()
                print("PASS", name)
            except AssertionError:
                fails += 1
                print("FAIL", name)
    print("fails =", fails)
    raise SystemExit(1 if fails else 0)
