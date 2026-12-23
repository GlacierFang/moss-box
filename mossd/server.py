"""HTTP + WebSocket 服务（Starlette + uvicorn，单端口 18861）。"""
import json
import logging
import shutil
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

    async def api_state(_request):
        st = engine.status()
        st["ok"] = True
        st["jobs"] = jobs.snapshot()
        return JSONResponse(st)

    async def api_config_get(_request):
        return JSONResponse({"ok": True, "config": engine.cfg})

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
                    if t == "ambient":
                        z = r.get("zone")
                        if z not in ZONES:
                            return _json_err("未知分区: %r" % (z,))
                        item["zone"] = z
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
        if "weather" in body and isinstance(body["weather"], dict):
            if "refresh_min" in body["weather"]:
                cfg["weather"]["refresh_min"] = max(1, int(body["weather"]["refresh_min"]))
        if "media" in body and isinstance(body["media"], dict):
            m = body["media"]
            if isinstance(m.get("weather"), dict):
                for slot, it in m["weather"].items():
                    if slot in cfg["media"]["weather"] and isinstance(it, dict):
                        for k in ("loop", "crossfade", "name"):
                            if k in it:
                                cfg["media"]["weather"][slot][k] = it[k]
            if isinstance(m.get("custom"), list):
                by_id = {x["id"]: x for x in cfg["media"].get("custom") or []}
                for it in m["custom"]:
                    if isinstance(it, dict) and it.get("id") in by_id:
                        for k in ("name", "loop", "crossfade"):
                            if k in it:
                                by_id[it["id"]][k] = it[k]
        engine.save_cfg()
        return JSONResponse({"ok": True, "config": engine.cfg})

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
                loc.get("timezone") or "Asia/Shanghai")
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
        if "muted" in body:
            rt["muted"] = bool(body["muted"])
        engine.save_cfg()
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
        loop = str(form.get("loop") or "loop")
        if loop not in ("loop", "pingpong", "crossfade"):
            loop = "loop"
        crossfade = float(form.get("crossfade") or 0.8)
        return f, {"loop": loop, "crossfade": crossfade}, form, None

    async def api_upload_weather(request):
        slot = request.path_params["slot"]
        cat, _, per = slot.partition("_")
        if cat not in ("sunny", "cloudy", "overcast", "rain", "storm", "snow") or per not in ("dawn", "day", "dusk", "night"):
            return _json_err("非法槽位: %s" % slot)
        f, opts, form, err = await _save_upload(request)
        if err:
            return err
        adir = ASSETS / "weather"
        adir.mkdir(parents=True, exist_ok=True)
        dest = adir / f"{slot}.mp4"
        with open(dest, "wb") as out:
            shutil.copyfileobj(f.file, out)
        job_id = f"weather:{slot}"
        jobs.start(job_id, slot, opts, dest)
        return JSONResponse({"ok": True, "job": job_id})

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
                "media_id": media_id, "loop": opts["loop"], "crossfade": opts["crossfade"]}
        jobs.start(f"custom:{cid}", media_id, opts, dest, extra=item)
        return JSONResponse({"ok": True, "job": f"custom:{cid}"})

    async def api_custom_update(request):
        cid = request.path_params["cid"]
        body = await request.json()
        for it in engine.cfg["media"].get("custom") or []:
            if it["id"] == cid:
                if "name" in body:
                    it["name"] = str(body["name"]).strip()[:40] or it["name"]
                for k in ("loop", "crossfade"):
                    if k in body:
                        it[k] = body[k]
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

    async def api_weather_delete(request):
        slot = request.path_params["slot"]
        w = engine.cfg["media"].get("weather") or {}
        if slot in w:
            del w[slot]
            engine.save_cfg()
            return JSONResponse({"ok": True})
        return _json_err("槽位为空", 404)

    async def api_thumb(request):
        mid = request.path_params["mid"]
        if not all(c.isalnum() or c in "_-" for c in mid):
            return _json_err("非法 id")
        p = media.media_dir(mid) / "thumb.jpg"
        if not p.exists():
            return Response(status_code=404)
        return FileResponse(str(p), media_type="image/jpeg",
                            headers={"Cache-Control": "no-store"})

    async def api_preview_jpg(_request):
        if not engine.last_jpeg:
            return Response(status_code=404)
        return Response(engine.last_jpeg, media_type="image/jpeg",
                        headers={"Cache-Control": "no-store"})

    return [
        Route("/health", health),
        Route("/admin", admin_redirect),
        Route("/admin/", admin_index),
        Mount("/admin/static", StaticFiles(directory=str(ADMIN_DIR)), name="admin-static"),
        Route("/admin/api/state", api_state),
        Route("/admin/api/config", api_config_get, methods=["GET"]),
        Route("/admin/api/config", api_config_put, methods=["PUT"]),
        Route("/admin/api/runtime", api_runtime, methods=["POST"]),
        Route("/admin/api/weather/geocode", api_geocode, methods=["POST"]),
        Route("/admin/api/weather/refresh", api_weather_refresh, methods=["POST"]),
        Route("/admin/api/media", api_media_list),
        Route("/admin/api/media/weather/{slot}/upload", api_upload_weather, methods=["POST"]),
        Route("/admin/api/media/weather/{slot}", api_weather_delete, methods=["DELETE"]),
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
        log.info("device connected: %s (total %d)", ws.client, len(engine.devices))
        try:
            while True:
                raw = await ws.receive_text()
                try:
                    msg = json.loads(raw)
                except Exception:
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
