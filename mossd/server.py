"""HTTP + WebSocket 服务（Starlette + uvicorn，单端口 18861）。"""
import json
import logging
import shutil
import socket
import time
import uuid
from pathlib import Path

from starlette.applications import Starlette
from starlette.responses import (FileResponse, HTMLResponse, JSONResponse,
                                 RedirectResponse, Response)
from starlette.routing import Mount, Route, WebSocketRoute
from starlette.staticfiles import StaticFiles
from starlette.websockets import WebSocket, WebSocketDisconnect

from . import media, weather
from .config import ASSETS, BASE, DATA, DEFAULTS, ZONES
from .engine import Engine
from .tasks import jobs

log = logging.getLogger("mossd.server")

ADMIN_DIR = BASE / "mossd" / "static" / "admin"
QUICK_KEYS = ("mode", "custom_index", "muted")


def _json_err(msg, code=400):
    return JSONResponse({"ok": False, "error": msg}, status_code=code)


def make_routes(engine: Engine):
    async def health(_request):
        return JSONResponse({"ok": True, "service": "moss-box", "version": "0.1.0",
                             "devices": len(engine.devices)})

    async def admin_redirect(_request):
        return RedirectResponse("/admin/", status_code=307)

    async def admin_index(_request):
        p = ADMIN_DIR / "index.html"
        return HTMLResponse(p.read_text(encoding="utf-8"),
                            headers={"Cache-Control": "no-store"})

    def _lan_ip():
        # UDP connect 不会真发包，只为让内核选一次路由、拿到本机出口 IP
        sk = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            sk.connect(("192.0.2.1", 80))
            return sk.getsockname()[0]
        except OSError:
            try:
                return socket.gethostbyname(socket.gethostname())
            except OSError:
                return None
        finally:
            sk.close()

    async def api_netinfo(_request):
        # 给手机端做入口自动切换用：告诉它服务端的局域网地址（IP 是 DHCP，会变）
        return JSONResponse({"ok": True, "lan_ip": _lan_ip(), "port": 18861,
                             "public_base": "https://ruohan.site/moss-box"})

    async def api_state(_request):
        st = engine.status()
        st["cfg_rev"] = engine.cfg.get("rev", 0)
        st["ok"] = True
        st["jobs"] = jobs.snapshot()
        return JSONResponse(st)

    async def api_config_get(_request):
        return JSONResponse({"ok": True, "config": engine.cfg, "rev": engine.cfg.get("rev", 0)})

    async def api_config_put(request):
        body = await request.json()
        log.info("config PUT keys=%s lamps=%s", list(body),
                 json.dumps(body.get("lamps"), ensure_ascii=False)[:500])
        cfg = engine.cfg
        if "location" in body:
            loc = body["location"] or {}
            for k in ("name", "timezone"):
                if k in loc:
                    cfg["location"][k] = str(loc[k])
            for k in ("lat", "lon"):
                if k in loc:
                    try:
                        cfg["location"][k] = float(loc[k])
                    except (TypeError, ValueError):
                        return _json_err(f"location.{k} 不是数字")
        if "lamps" in body:
            lp = body["lamps"] or {}
            if "roles" in lp:
                roles = lp["roles"]
                if not isinstance(roles, list) or len(roles) != 6:
                    return _json_err("lamps.roles 必须是 6 项")
                clean = []
                for r in roles:
                    if not isinstance(r, dict):
                        return _json_err("lamps.roles 项必须是对象")
                    t = r.get("type")
                    if t not in {"white", "ambient", "fixed", "off"}:
                        return _json_err("未知灯珠角色: %r" % (t,))
                    item = {"type": t}
                    if t == "fixed":
                        col = r.get("color") or [127, 127, 127]
                        item["color"] = [max(0, min(255, int(c))) for c in list(col)[:3]]
                    clean.append(item)
                cfg["lamps"]["roles"] = clean
            for k in ("damping", "saturation", "brightness_max"):
                if k in lp:
                    cfg["lamps"][k] = lp[k]
            for sub in ("white", "night"):
                if sub in lp and isinstance(lp[sub], dict):
                    cfg["lamps"][sub].update(lp[sub])
            if "white_color" in lp:
                col = lp["white_color"] or [255, 220, 170]
                cfg["lamps"]["white_color"] = [max(0, min(255, int(c))) for c in list(col)[:3]]
            if "white_brightness" in lp:
                try:
                    cfg["lamps"]["white_brightness"] = max(0, min(255, int(lp["white_brightness"])))
                except (TypeError, ValueError):
                    return _json_err("lamps.white_brightness 必须是 0-255 的整数")
        if "device" in body and isinstance(body["device"], dict):
            dv = body["device"]
            dd = cfg.setdefault("device", {})
            for k, lo, hi in (("rot", 0, 3), ("invert", 0, 1), ("rgb_order", 0, 1), ("led_brightness", 0, 255)):
                if k in dv:
                    try:
                        dd[k] = max(lo, min(hi, int(dv[k])))
                    except (TypeError, ValueError):
                        return _json_err("device.%s 必须是整数" % k)
            if "led_order" in dv:
                lo2 = str(dv["led_order"]).upper()
                if lo2 not in ("GRB", "RGB"):
                    return _json_err("device.led_order 只能是 GRB 或 RGB")
                dd["led_order"] = lo2
            if "proxy_q" in dv:
                # 代理帧质量：0=关（用原帧）；越小 → 字节越少 → 设备解码越快 → 实际出画越高
                try:
                    dd["proxy_q"] = max(0, min(95, int(dv["proxy_q"])))
                except (TypeError, ValueError):
                    return _json_err("device.proxy_q 必须是 0-95 的整数")
            if "proxy_blur" in dv:
                try:
                    dd["proxy_blur"] = max(0.0, min(1.0, float(dv["proxy_blur"])))
                except (TypeError, ValueError):
                    return _json_err("device.proxy_blur 必须是 0-1 的小数")
        if "weather" in body and isinstance(body["weather"], dict):
            if "refresh_min" in body["weather"]:
                cfg["weather"]["refresh_min"] = max(1, int(body["weather"]["refresh_min"]))
        if "media" in body and isinstance(body["media"], dict):
            m = body["media"]
            if "fps" in m:
                try:
                    cfg["media"]["fps"] = max(1, min(30, int(m["fps"])))
                except (TypeError, ValueError):
                    return _json_err("media.fps 必须是 1-30 的整数")
        engine.save_cfg()
        # 配置一改就推给在线设备：显示/灯珠那几项立即生效（不用重启）
        import asyncio as _asyncio
        _asyncio.create_task(engine.push_device_cfg())
        return JSONResponse({"ok": True, "config": engine.cfg, "rev": engine.cfg.get("rev", 0)})

    async def api_geocode(request):
        body = await request.json()
        q = str(body.get("q") or "").strip()
        if not q:
            return _json_err("q 不能为空")
        try:
            results = await __import__("asyncio").to_thread(weather.geocode, q)
        except Exception as e:
            return _json_err("geocode 失败: %s" % e, 502)
        return JSONResponse({"ok": True, "results": results})

    async def api_weather_refresh(_request):
        loc = engine.cfg["location"]
        try:
            data = await __import__("asyncio").to_thread(
                weather.fetch_forecast, loc.get("lat"), loc.get("lon"),
                loc.get("timezone") or "Asia/Shanghai", loc.get("name"))
        except Exception as e:
            return _json_err("天气刷新失败: %s" % e, 502)
        engine.cfg["weather_cache"] = data
        engine.save_cfg()
        return JSONResponse({"ok": True, "weather": data})

    async def api_runtime(request):
        body = await request.json()
        rt = engine.cfg["runtime"]
        if "mode" in body and body["mode"] in ("weather", "custom"):
            rt["mode"] = body["mode"]
        if "custom_index" in body:
            rt["custom_index"] = max(0, int(body["custom_index"]))
        if "custom_id" in body:
            # ★ 按素材 id 选（而不是下标）：列表顺序一变（后台 ↑↓ 调序 / 增删），
            #   下标就会指到别的素材上 —— App 里点「森林蘑菇」却播成别的片段。
            cid = str(body["custom_id"] or "")
            items = engine.cfg["media"].get("custom") or []
            hit = next((i for i, it in enumerate(items) if it.get("id") == cid), None)
            if hit is None:
                return _json_err("找不到自定义素材: %s" % cid, 404)
            rt["mode"] = "custom"
            rt["custom_index"] = hit
        if "muted" in body:
            rt["muted"] = bool(body["muted"])
        engine.save_cfg()
        log.info("runtime <- mode=%s custom_index=%s custom_id=%s muted=%s (from %s)",
                 rt.get("mode"), rt.get("custom_index"), body.get("custom_id"), rt.get("muted"),
                 request.client.host if request.client else "?")
        return JSONResponse({"ok": True, "runtime": rt})

    # ---------- 媒体 ----------
    async def api_media_list(_request):
        w = engine.cfg["media"].get("weather") or {}
        slots = []
        for cat in ("sunny", "cloudy", "overcast", "rain", "storm", "snow"):
            for per in ("dawn", "day", "dusk", "night"):
                key = f"{cat}_{per}"
                it = w.get(key)
                slots.append({"slot": key, "category": cat, "period": per,
                              "item": it})
        return JSONResponse({"ok": True, "weather": slots,
                             "custom": engine.cfg["media"].get("custom") or []})

    async def _save_upload(request):
        form = await request.form()
        f = form.get("file")
        if f is None:
            return None, None, form, _json_err("缺少 file 字段")
        return f, {}, form, None

    async def api_upload_custom(request):
        f, opts, form, err = await _save_upload(request)
        if err:
            return err
        name = str(form.get("name") or request.query_params.get("name") or "").strip()
        items = engine.cfg["media"].setdefault("custom", [])
        if len(items) >= 10:
            return _json_err("自定义池最多 10 组")
        cid = uuid.uuid4().hex[:10]
        media_id = f"custom_{cid}"
        adir = ASSETS / "custom"
        adir.mkdir(parents=True, exist_ok=True)
        dest = adir / f"{media_id}.mp4"
        with open(dest, "wb") as out:
            shutil.copyfileobj(f.file, out)
        item = {"id": cid, "name": name or f"自定义 {len(items) + 1}",
                "media_id": media_id}
        jobs.start(f"custom:{cid}", media_id, opts, dest, extra=item)
        return JSONResponse({"ok": True, "job": f"custom:{cid}"})

    async def api_custom_update(request):
        cid = request.path_params["cid"]
        body = await request.json()
        for it in engine.cfg["media"].get("custom") or []:
            if it["id"] == cid:
                if "name" in body:
                    it["name"] = str(body["name"]).strip()[:40] or it["name"]
                engine.save_cfg()
                return JSONResponse({"ok": True, "item": it})
        return _json_err("找不到自定义素材", 404)

    async def api_custom_delete(request):
        cid = request.path_params["cid"]
        items = engine.cfg["media"].get("custom") or []
        for i, it in enumerate(items):
            if it["id"] == cid:
                items.pop(i)
                rt = engine.cfg["runtime"]
                if rt.get("custom_index", 0) >= len(items):
                    rt["custom_index"] = 0
                    if not items:
                        rt["mode"] = "weather"
                engine.save_cfg()
                return JSONResponse({"ok": True})
        return _json_err("找不到自定义素材", 404)

    async def api_custom_reorder(request):
        body = await request.json()
        order = body.get("order") or []
        items = engine.cfg["media"].get("custom") or []
        by_id = {it["id"]: it for it in items}
        new = [by_id[i] for i in order if i in by_id]
        new += [it for it in items if it["id"] not in set(order)]
        engine.cfg["media"]["custom"] = new
        engine.save_cfg()
        return JSONResponse({"ok": True, "custom": new})

    async def api_thumb(request):
        mid = request.path_params["mid"]
        if not all(c.isalnum() or c in "_-" for c in mid):
            return _json_err("非法 id")
        p = media.media_dir(mid) / "thumb.jpg"
        if not p.exists():
            # 素材已删/转码未完成 → 返回灰色占位图，别给前端 404 报错
            return Response(media.placeholder_thumb(), media_type="image/jpeg",
                            headers={"Cache-Control": "no-store", "X-Moss-Placeholder": "1"})
        return FileResponse(str(p), media_type="image/jpeg",
                            headers={"Cache-Control": "no-store"})

    async def api_preview_jpg(_request):
        if not engine.last_jpeg:
            # 还没拿到首帧 → 给占位图，别让前端控制台刷 404
            return Response(media.placeholder_thumb(), media_type="image/jpeg",
                            headers={"Cache-Control": "no-store", "X-Moss-Placeholder": "1"})
        return Response(engine.last_jpeg, media_type="image/jpeg",
                        headers={"Cache-Control": "no-store"})

    return [
        Route("/health", health),
        Route("/admin", admin_redirect),
        Route("/admin/", admin_index),
        Mount("/admin/static", StaticFiles(directory=str(ADMIN_DIR)), name="admin-static"),
        Route("/admin/api/state", api_state),
        Route("/admin/api/netinfo", api_netinfo),
        Route("/admin/api/config", api_config_get, methods=["GET"]),
        Route("/admin/api/config", api_config_put, methods=["PUT"]),
        Route("/admin/api/runtime", api_runtime, methods=["POST"]),
        Route("/admin/api/weather/geocode", api_geocode, methods=["POST"]),
        Route("/admin/api/weather/refresh", api_weather_refresh, methods=["POST"]),
        Route("/admin/api/media", api_media_list),
        Route("/admin/api/media/custom/upload", api_upload_custom, methods=["POST"]),
        Route("/admin/api/media/custom/{cid}", api_custom_update, methods=["POST"]),
        Route("/admin/api/media/custom/{cid}", api_custom_delete, methods=["DELETE"]),
        Route("/admin/api/media/custom/reorder/all", api_custom_reorder, methods=["POST"]),
        Route("/admin/api/thumb/{mid}", api_thumb),
        Route("/admin/api/preview.jpg", api_preview_jpg),
    ]


def create_app(engine: Engine):
    routes = make_routes(engine)

    async def device_ws(ws: WebSocket):
        await ws.accept()
        engine.devices.add(ws)
        engine.ready[ws] = True
        engine.device_state[ws] = {"fw": None, "acks": 0, "frames": 0, "last_ack": 0}
        log.info("device connected: %s (total %d)", ws.client, len(engine.devices))
        try:
            while True:
                raw = await ws.receive_text()
                try:
                    msg = json.loads(raw)
                except Exception:
                    continue
                if msg.get("event") == "hello":
                    st = engine.device_state.setdefault(ws, {})
                    st["fw"] = str(msg.get("fw") or "?")
                    log.info("device hello: fw=%s", st["fw"])
                    # 设备一连上就把显示/灯珠设置推过去（固件支持的话立即生效）
                    await engine.push_device_cfg(ws)
                    continue
                if msg.get("event") == "ack":
                    engine.ready[ws] = True
                    st = engine.device_state.setdefault(ws, {})
                    st["acks"] = st.get("acks", 0) + 1
                    now = time.time()
                    st["last_ack"] = now
                    engine.last_ack_ts = now
                    sent = st.get("sent_at") or 0
                    if sent:
                        rtt = int((now - sent) * 1000)
                        st["rtt_ms"] = rtt
                        st["rtt_avg"] = int(0.7 * (st.get("rtt_avg") or rtt) + 0.3 * rtt)
                    continue
                if msg.get("event") == "button":
                    action = msg.get("action")
                    if action in ("single_click", "double_click", "long_press"):
                        engine.handle_button(action)
                        log.info("button: %s -> mode=%s", action, engine.cfg["runtime"].get("mode"))
        except WebSocketDisconnect:
            pass
        except Exception:
            log.exception("device ws error")
        finally:
            engine.devices.discard(ws)
            engine.ready.pop(ws, None)
            engine.sent_at.pop(ws, None)
            engine.device_state.pop(ws, None)
            log.info("device disconnected (total %d)", len(engine.devices))

    routes.append(WebSocketRoute("/device", device_ws))

    import asyncio
    from contextlib import asynccontextmanager

    @asynccontextmanager
    async def lifespan(_app):
        tasks = [asyncio.create_task(engine.broadcast_loop()),
                 asyncio.create_task(engine.weather_loop())]
        engine._tasks = tasks
        try:
            yield
        finally:
            for t in tasks:
                t.cancel()

    return Starlette(routes=routes, lifespan=lifespan)
