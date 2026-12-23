"""播放引擎：选片 → 帧定位（loop/pingpong/crossfade）→ 灯珠混色/阻尼/作息 → 19B 头 + JPEG。"""
import asyncio
import io
import logging
import time
from datetime import datetime

from PIL import Image

from . import media, weather
from .config import DATA, ZONES

log = logging.getLogger("mossd.engine")

WHITE_DEFAULT = (255, 220, 170)


def _scale(c, k):
    return tuple(max(0, min(255, round(v * k))) for v in c)


def _saturate(c, sat):
    r, g, b = c
    gray = (r + g + b) / 3
    return tuple(max(0, min(255, round(gray + (v - gray) * sat))) for v in (r, g, b))


class Engine:
    def __init__(self, cfg, save_cfg):
        self.cfg = cfg
        self.save_cfg = save_cfg
        self.devices = set()
        self._play_key = None
        self._epoch = 0.0
        self._lamp_state = [(0.0, 0.0, 0.0)] * 6
        self.last_header = bytes(19)
        self.last_jpeg = None
        self.last_tick = 0.0
        self._stop = None
        self._blend_cache = {}

    # ---------- 选片 ----------
    def _pick_slot(self, category, period):
        w = self.cfg["media"]["weather"]
        order = [f"{category}_{period}"] + \
                [f"{category}_{p}" for p in ("day", "dusk", "night", "dawn") if p != period] + \
                ["sunny_day"]
        for k in order:
            if k in w and w[k].get("frames"):
                return k, w[k]
        for k, v in w.items():
            if v.get("frames"):
                return k, v
        return None, None

    def selection(self, now=None):
        """返回 (key, item dict) ；无任何可用素材返回 (None, None)。"""
        rt = self.cfg["runtime"]
        if rt.get("mode") == "custom":
            items = self.cfg["media"].get("custom") or []
            if items:
                idx = int(rt.get("custom_index") or 0) % len(items)
                it = items[idx]
                return f"custom:{it['id']}", it
        cache = self.cfg.get("weather_cache") or {}
        cat = weather.wmo_category(cache.get("code"))
        period = weather.current_period(cache, now)
        return self._pick_slot(cat, period)

    # ---------- 帧定位 ----------
    def frame_at(self, item, elapsed):
        """返回 (jpeg_bytes, 取灯色的帧号, 说明)。"""
        mid = item.get("media_id") or item.get("id")
        n = int(item.get("frames") or 0)
        fps = float(item.get("fps") or 10)
        if n <= 0:
            return None, 0
        t = max(0, int(elapsed * fps))
        loop = item.get("loop") or "loop"
        if loop == "pingpong" and n > 1:
            period = 2 * n - 2
            p = t % period
            idx = p if p < n else period - p
            return media.frame_bytes(mid, idx), idx
        if loop == "crossfade":
            c = round(float(item.get("crossfade") or 0.8) * fps)
            if 0 < c and 2 * c < n:
                p = t % n
                if p >= n - c:
                    k = p - (n - c)
                    alpha = (k + 1) / (c + 1)
                    a = media.frame_bytes(mid, p)
                    b = media.frame_bytes(mid, k)
                    if a and b:
                        blended = self._blend(mid, p, k, alpha)
                        return blended, p
                return media.frame_bytes(mid, p), p
        p = t % n
        return media.frame_bytes(mid, p), p

    def _blend(self, mid, p, k, alpha):
        key = (mid, p, k)
        cached = self._blend_cache.get(key)
        if cached is not None:
            return cached
        a = Image.open(io.BytesIO(media.frame_bytes(mid, p))).convert("RGB")
        b = Image.open(io.BytesIO(media.frame_bytes(mid, k))).convert("RGB")
        out = Image.blend(a, b, max(0.0, min(1.0, alpha)))
        buf = io.BytesIO()
        out.save(buf, "JPEG", quality=80)
        data = buf.getvalue()
        if len(self._blend_cache) > 64:
            self._blend_cache.clear()
        self._blend_cache[key] = data
        return data

    # ---------- 灯光 ----------
    def white_factor(self, now):
        w = self.cfg["lamps"]["white"]
        s = weather.parse_hhmm(w.get("start"))
        e = weather.parse_hhmm(w.get("end"))
        if s is None or e is None:
            return 1.0
        cur = now.hour * 60 + now.minute + now.second / 60.0
        if not weather.in_window(cur, s, e):
            return 0.0
        span = (e - s) % (24 * 60) or 1440
        into = (cur - s) % (24 * 60)
        left = span - into
        f = 1.0
        fi = float(w.get("fade_in_min") or 0)
        fo = float(w.get("fade_out_min") or 0)
        if fi > 0:
            f = min(f, into / fi)
        if fo > 0:
            f = min(f, left / fo)
        return max(0.0, min(1.0, f))

    def night_active(self, now):
        nl = self.cfg["lamps"]["night"]
        s = weather.parse_hhmm(nl.get("start"))
        e = weather.parse_hhmm(nl.get("end"))
        if s is None or e is None:
            return False
        cur = now.hour * 60 + now.minute
        return weather.in_window(cur, s, e)

    def compute_lamps(self, zone_bytes, now):
        """返回 (backlight 0-255, [(r,g,b)]*6)。"""
        rt = self.cfg["runtime"]
        lp = self.cfg["lamps"]
        muted = bool(rt.get("muted"))
        night = self.night_active(now)
        night_cfg = lp["night"]
        amb_scale = float(night_cfg.get("ambient_scale") or 1.0) if night else 1.0
        screen_scale = float(night_cfg.get("screen_scale") or 1.0) if night else 1.0

        backlight = 0 if (muted or (night and night_cfg.get("screen_off"))) else round(255 * screen_scale)

        white_f = self.white_factor(now)
        wcfg = lp["white"]
        wcolor = _scale(tuple(wcfg.get("color") or WHITE_DEFAULT), white_f)

        damping = max(0.0, min(1.0, float(lp.get("damping") if lp.get("damping") is not None else 0.12)))
        sat = float(lp.get("saturation") if lp.get("saturation") is not None else 1.0)
        bmax = float(lp.get("brightness_max") if lp.get("brightness_max") is not None else 255) / 255.0

        out = []
        roles = lp.get("roles") or []
        for i in range(6):
            role = roles[i] if i < len(roles) else {"type": "off"}
            typ = role.get("type", "off")
            if typ == "white":
                target = wcolor
            elif typ == "fixed" and not muted:
                target = _scale(tuple(role.get("color") or (127, 127, 127)), bmax * amb_scale)
            elif typ == "ambient" and not muted:
                z = role.get("zone") or ZONES[i % 6]
                zi = ZONES.index(z) if z in ZONES else i
                raw = tuple(zone_bytes[zi * 3: zi * 3 + 3]) if len(zone_bytes) >= 30 else (0, 0, 0)
                target = _scale(_saturate(raw, sat), bmax * amb_scale)
            else:
                target = (0, 0, 0)

            prev = self._lamp_state[i]
            if typ == "ambient" and not muted and damping > 0:
                cur = tuple(prev[c] * (1 - damping) + target[c] * damping for c in range(3))
            else:
                cur = tuple(float(v) for v in target)
            self._lamp_state[i] = cur
            out.append(tuple(int(max(0, min(255, round(v)))) for v in cur))
        return backlight, out

    # ---------- 主 tick ----------
    def tick(self, now=None):
        now = now or datetime.now(weather.TZ_CN).replace(tzinfo=None)
        ts = time.time()
        key, item = self.selection(now)
        if not item:
            return None, None
        if key != self._play_key:
            self._play_key = key
            self._epoch = ts
        elapsed = ts - self._epoch
        jpeg, fidx = self.frame_at(item, elapsed)
        if jpeg is None:
            return None, None

        mid = item.get("media_id") or item.get("id")
        lights = media.load_lights(mid)
        z = lights[fidx * 30: fidx * 30 + 30] if fidx * 30 + 30 <= len(lights) else b""
        backlight, lamps = self.compute_lamps(z, now)
        header = bytes([backlight]) + b"".join(bytes(c) for c in lamps)
        self.last_header = header
        self.last_jpeg = jpeg
        self.last_tick = ts
        return header, jpeg

    def header_only(self, now=None):
        now = now or datetime.now(weather.TZ_CN).replace(tzinfo=None)
        backlight, lamps = self.compute_lamps(b"", now)
        return bytes([backlight]) + b"".join(bytes(c) for c in lamps)

    # ---------- 按键 ----------
    def handle_button(self, action):
        rt = self.cfg["runtime"]
        items = self.cfg["media"].get("custom") or []
        if action == "double_click":
            rt["mode"] = "weather"
        elif action == "long_press":
            rt["muted"] = not bool(rt.get("muted"))
        elif action == "single_click":
            if rt.get("mode") == "custom" and items:
                idx = int(rt.get("custom_index") or 0) + 1
                if idx >= len(items):
                    rt["mode"] = "weather"
                    rt["custom_index"] = 0
                else:
                    rt["custom_index"] = idx
            elif items:
                rt["mode"] = "custom"
                rt["custom_index"] = 0
        self.save_cfg()
        return rt

    def status(self, now=None):
        now = now or datetime.now(weather.TZ_CN).replace(tzinfo=None)
        key, item = self.selection(now)
        cache = self.cfg.get("weather_cache") or {}
        cat = weather.wmo_category(cache.get("code"))
        period = weather.current_period(cache, now)
        lp = self.cfg["lamps"]
        backlight, lamps = self.compute_lamps(b"", now)
        return {
            "devices": len(self.devices),
            "mode": self.cfg["runtime"].get("mode"),
            "muted": bool(self.cfg["runtime"].get("muted")),
            "custom_index": self.cfg["runtime"].get("custom_index"),
            "play_key": key,
            "play_name": (item or {}).get("name") or key,
            "weather": {"code": cache.get("code"), "temp": cache.get("temp"),
                        "category": cat, "category_cn": weather.WEATHER_CN.get(cat),
                        "period": period, "period_cn": weather.PERIOD_CN.get(period, period),
                        "sunrise": cache.get("sunrise"), "sunset": cache.get("sunset"),
                        "fetched_at": cache.get("fetched_at")},
            "location": self.cfg["location"].get("name"),
            "night": self.night_active(now),
            "white_factor": round(self.white_factor(now), 3),
            "backlight": backlight,
            "lamps": [list(c) for c in lamps],
            "last_tick": self.last_tick,
            "has_frame": self.last_jpeg is not None,
            "frame_bytes": len(self.last_jpeg or b""),
        }

    # ---------- 后台循环 ----------
    async def broadcast_loop(self):
        while True:
            try:
                fps = 10.0
                key, item = self.selection()
                if item and item.get("fps"):
                    fps = float(item["fps"])
                header, jpeg = self.tick()
                if jpeg is not None and self.devices:
                    msg = header + jpeg
                    dead = []
                    for ws in list(self.devices):
                        try:
                            await ws.send_bytes(msg)
                        except Exception:
                            dead.append(ws)
                    for ws in dead:
                        self.devices.discard(ws)
                await asyncio.sleep(max(1.0 / max(fps, 1.0), 0.01))
            except asyncio.CancelledError:
                raise
            except Exception:
                log.exception("broadcast_loop error")
                await asyncio.sleep(1)

    async def weather_loop(self):
        while True:
            try:
                refresh_min = float(self.cfg.get("weather", {}).get("refresh_min") or 15)
                cache = self.cfg.get("weather_cache") or {}
                age = time.time() - float(cache.get("fetched_at") or 0)
                if age >= refresh_min * 60 or not cache.get("code"):
                    loc = self.cfg["location"]
                    data = await asyncio.to_thread(
                        weather.fetch_forecast, loc.get("lat"), loc.get("lon"),
                        loc.get("timezone") or "Asia/Shanghai")
                    self.cfg["weather_cache"] = data
                    self.save_cfg()
                    log.info("weather refreshed: code=%s", data.get("code"))
                await asyncio.sleep(30)
            except asyncio.CancelledError:
                raise
            except Exception as e:
                log.warning("weather_loop error: %s", e)
                await asyncio.sleep(60)
