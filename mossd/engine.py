"""播放引擎：选片 → 帧定位（直接循环）→ 灯珠混色/阻尼/作息 → 19B 头 + JPEG。"""
import asyncio
import json
import logging
import time
from datetime import datetime

from . import media, weather
from .config import DATA

log = logging.getLogger("mossd.engine")

WHITE_DEFAULT = (255, 220, 170)


def _scale(c, k):
    return tuple(max(0, min(255, round(v * k))) for v in c)


def _saturate(c, sat):
    r, g, b = c
    gray = (r + g + b) / 3
    return tuple(max(0, min(255, round(gray + (v - gray) * sat))) for v in (r, g, b))


def _lift(c, gamma=0.5):
    """亮度归一化：按 gamma 提亮暗部（保留色相/饱和度与各栏相对亮度差）——
    夜景这类暗画面取色不至于接近全黑，同时亮的那栏仍然更亮。"""
    return tuple(max(0, min(255, round(255 * (max(0, v) / 255) ** gamma))) for v in c)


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
        self.ready = {}       # ws -> 是否可以再发一帧（设备 ack 放行）
        self.sent_at = {}     # ws -> 上次发送时间
        self.dropped = 0      # 因设备未 ack 而丢弃的帧数
        self._last_send_at = 0.0  # 上次发送时刻（fps 限速用）
        self.device_state = {}  # ws -> {"fw": str|None, "acks": int, "frames": int, "last_ack": ts}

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
        cat = cache.get("cat") or weather.wmo_category(cache.get("code"))
        period = weather.current_period(cache, now)
        return self._pick_slot(cat, period)

    # ---------- 帧定位 ----------
    def frame_at(self, item, elapsed):
        """返回 (jpeg_bytes, 取灯色的帧号)。固定直接循环；输出帧率与内容帧率解耦。"""
        mid = item.get("media_id") or item.get("id")
        n = int(item.get("frames") or 0)
        cfps = float(item.get("fps") or media.CONTENT_FPS)
        if n <= 0:
            return None, 0
        t = max(0, int(elapsed * cfps))
        idx = t % n
        return media.frame_bytes(mid, idx), idx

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
        wcolor = _scale(tuple(lp.get("white_color") or WHITE_DEFAULT), white_f)
        wb = max(0.0, min(1.0, float(lp.get("white_brightness") if lp.get("white_brightness") is not None else 255) / 255.0))

        damping = max(0.0, min(1.0, float(lp.get("damping") if lp.get("damping") is not None else 0.12)))
        sat = float(lp.get("saturation") if lp.get("saturation") is not None else 1.0)
        bmax = float(lp.get("brightness_max") if lp.get("brightness_max") is not None else 255) / 255.0

        out = []
        roles = lp.get("roles") or []
        for i in range(6):
            role = roles[i] if i < len(roles) else {"type": "off"}
            typ = role.get("type", "off")
            if typ == "white":
                target = _scale(wcolor, wb)
            elif typ == "fixed" and not muted:
                target = _scale(tuple(role.get("color") or (127, 127, 127)), bmax * amb_scale)
            elif typ == "ambient" and not muted:
                # 灯珠 i 固定取画面正对它那一栏（右→左：i=0 最右）
                raw = tuple(zone_bytes[i * 3: i * 3 + 3]) if len(zone_bytes) >= 18 else (0, 0, 0)
                target = _scale(_lift(_saturate(raw, sat)), bmax * amb_scale)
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
        z = lights[fidx * 18: fidx * 18 + 18] if fidx * 18 + 18 <= len(lights) else b""
        backlight, lamps = self.compute_lamps(z, now)
        header = bytes([backlight]) + b"".join(bytes(c) for c in lamps)
        self.last_header = header
        self.last_jpeg = jpeg   # 后台预览用原帧（清晰）
        self.last_tick = ts
        # 发给设备的可用代理帧（低质量 → 设备解码快 → 实际出画高）；后台预览仍是原帧
        dev = self.cfg.get("device") or {}
        try:
            pq = int(dev.get("proxy_q") or 0)
        except (TypeError, ValueError):
            pq = 0
        if pq:
            try:
                pblur = float(dev.get("proxy_blur") or 0)
            except (TypeError, ValueError):
                pblur = 0
            pj = media.proxy_bytes(mid, fidx, pq, pblur)
            if pj:
                jpeg = pj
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

    def device_list(self):
        """每台设备的状态：固件版本、是否响应 ack（老固件没有 ack → 会静默降速）。"""
        out = []
        now = time.time()
        for ws in list(self.devices):
            st = self.device_state.get(ws) or {}
            acks = st.get("acks", 0)
            last_ack = st.get("last_ack", 0)
            out.append({
                "fw": st.get("fw"),
                "acks": acks,
                "frames": st.get("frames", 0),
                "ack_ok": bool(acks) and (now - last_ack) < 10.0,
                "rtt_ms": st.get("rtt_ms", 0),
                "rtt_avg": st.get("rtt_avg", 0),
            })
        return out

    def _slot_cn(self, key):
        """sunny_day → 晴·昼（只读展示用）。"""
        if not key or "_" not in key:
            return key or ""
        cat, _, per = key.partition("_")
        cn = weather.WEATHER_CN.get(cat) or cat
        pcn = weather.PERIOD_CN.get(per, per)
        return f"{cn}·{pcn}"

    def status(self, now=None):
        now = now or datetime.now(weather.TZ_CN).replace(tzinfo=None)
        key, item = self.selection(now)
        cache = self.cfg.get("weather_cache") or {}
        cat = cache.get("cat") or weather.wmo_category(cache.get("code"))
        period = weather.current_period(cache, now)
        lp = self.cfg["lamps"]
        backlight, lamps = self.compute_lamps(b"", now)
        return {
            "devices": len(self.devices),
            "mode": self.cfg["runtime"].get("mode"),
            "muted": bool(self.cfg["runtime"].get("muted")),
            "custom_index": self.cfg["runtime"].get("custom_index"),
            "play_key": key,
            "play_name": self._slot_cn(key) if key in weather.WEATHER_CN or
                          (key and key.split("_")[0] in weather.WEATHER_CN)
                          else ((item or {}).get("name") or key),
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
            "fps": self.out_fps(),
            "dropped": self.dropped,
            "last_gap_ms": getattr(self, "last_gap_ms", 0),
            "last_cycle_ms": getattr(self, "last_cycle_ms", 0),
            "device_list": self.device_list(),
            "has_frame": self.last_jpeg is not None,
            "frame_bytes": len(self.last_jpeg or b""),
        }

    # ---------- 后台循环 ----------
    def out_fps(self):
        try:
            fps = float(self.cfg["media"].get("fps") or 15)
        except (TypeError, ValueError):
            fps = 15.0
        return max(1.0, min(30.0, fps))

    async def _pace(self, interval):
        """等到「设备已 ack 就绪」且「没超频」再发下一帧。

        旧逻辑是发完固定 sleep(1/fps)，完全不看设备 ack → 每次白白多等 66ms。
        现在改成事件驱动：ack 一到就立刻发下一帧（仍受 fps 上限约束）。
        """
        while True:
            if not self.devices:
                return
            now = time.time()
            # ★ 0.1.25：ack 看门狗必须放在这里（等 ready 之前）。
            #   旧代码把看门狗放在「发帧之后」那段循环里，而 _pace 又在等 ready：
            #   设备一旦不回 ack，ready 永远是 False → _pace 永远不返回 →
            #   整个推流死锁（设备只收到第一帧，之后屏幕再也不更新）。
            for ws in list(self.devices):
                if not self.ready.get(ws, True) and now - self.sent_at.get(ws, 0.0) > 3.0:
                    self.ready[ws] = True
            ready = any(self.ready.get(ws, True) for ws in self.devices)
            if ready and (now - self._last_send_at) >= interval:
                return
            await asyncio.sleep(0.003)

    async def broadcast_loop(self):
        while True:
            try:
                fps = self.out_fps()
                if not self.devices:
                    # 没有设备：不推流，但低频刷新一下“当前画面”（后台预览要用），省 CPU
                    self.tick()
                    await asyncio.sleep(0.5)
                    continue
                # 等设备就绪（ack 到了）再取帧发送：帧永远是“当下的”，不排队、不撕裂
                await self._pace(1.0 / fps)
                if not self.devices:
                    continue
                header, jpeg = self.tick()
                if jpeg is not None and self.devices:
                    msg = header + jpeg
                    now = time.time()
                    dead = []
                    for ws in list(self.devices):
                        # 设备端画完一帧才 ack；未 ack 说明设备还在忙 → 本帧直接丢掉，
                        # 下次只发最新帧（丢旧帧、不堆积、不撕裂）
                        if not self.ready.get(ws, True):
                            # 设备还没 ack：中间帧直接丢；看门狗 3s（> 设备最坏一帧耗时）
                            if now - self.sent_at.get(ws, 0.0) > 3.0:
                                self.ready[ws] = True
                            else:
                                self.dropped += 1
                                continue
                        try:
                            await ws.send_bytes(msg)
                            self.ready[ws] = False
                            self.sent_at[ws] = now
                            st = self.device_state.setdefault(ws, {})
                            st["frames"] = st.get("frames", 0) + 1
                            st["sent_at"] = now
                            self._last_send_at = now
                            # 诊断：ack→下一帧发出的间隙、上一帧发出→本帧发出的周期
                            la = getattr(self, "last_ack_ts", 0.0)
                            self.last_gap_ms = int((now - la) * 1000) if la else 0
                            ps = getattr(self, "_prev_send_ts", 0.0)
                            self.last_cycle_ms = int((now - ps) * 1000) if ps else 0
                            self._prev_send_ts = now
                        except Exception:
                            dead.append(ws)
                    for ws in dead:
                        self.devices.discard(ws)
                        self.ready.pop(ws, None)
                        self.sent_at.pop(ws, None)
                        self.device_state.pop(ws, None)
                await asyncio.sleep(1.0 / fps)
            except asyncio.CancelledError:
                raise
            except Exception:
                log.exception("broadcast_loop error")
                await asyncio.sleep(1)

    # ---------- 设备侧设置（屏幕旋转/反色/色彩序/灯珠色序/亮度）：文本 JSON，运行时生效 ----------
    def device_cfg_msg(self):
        d = self.cfg.get("device") or {}
        return json.dumps({
            "type": "cfg",
            "rot": int(d.get("rot", 1)),
            "inv": int(d.get("invert", 0)),
            "rgb": int(d.get("rgb_order", 0)),
            "ledord": str(d.get("led_order", "GRB")).upper(),
            "ledbrt": int(d.get("led_brightness", 200)),
        }, separators=(",", ":"))

    async def push_device_cfg(self, ws=None):
        try:
            msg = self.device_cfg_msg()
        except Exception:
            log.exception("device_cfg_msg")
            return
        targets = [ws] if ws is not None else list(self.devices)
        for w in targets:
            try:
                await w.send_text(msg)
            except Exception:
                pass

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
                        loc.get("timezone") or "Asia/Shanghai", loc.get("name"))
                    self.cfg["weather_cache"] = data
                    self.save_cfg()
                    log.info("weather refreshed: code=%s", data.get("code"))
                await asyncio.sleep(30)
            except asyncio.CancelledError:
                raise
            except Exception as e:
                log.warning("weather_loop error: %s", e)
                await asyncio.sleep(60)
