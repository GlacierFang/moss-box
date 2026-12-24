#!/usr/bin/env python3
"""一次性迁移：清掉 loop/crossfade、白光颜色外移、输出帧率写 15，并按内容帧率重转码全部素材。"""
import json
import sys
import time
from pathlib import Path

BASE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(BASE))
from mossd import media  # noqa: E402
from mossd.config import load_config, save_config, DEFAULTS  # noqa: E402

cfg = load_config()

# 1) 配置迁移
cfg.setdefault("media", {})["fps"] = int(cfg["media"].get("fps") or 15)
for slot, it in (cfg["media"].get("weather") or {}).items():
    it.pop("loop", None)
    it.pop("crossfade", None)
for it in cfg["media"].get("custom") or []:
    it.pop("loop", None)
    it.pop("crossfade", None)
lamps = cfg.setdefault("lamps", {})
wc = lamps.get("white", {}).pop("color", None)
lamps["white_color"] = wc or lamps.get("white_color") or DEFAULTS["lamps"]["white_color"]
save_config(cfg)
print("config migrated: media.fps=%s white_color=%s" % (cfg["media"]["fps"], lamps["white_color"]))

# 2) 重转码（内容帧率）
t0 = time.time()
jobs = []
for slot in sorted((cfg["media"].get("weather") or {}).keys()):
    src = BASE / "assets" / "weather" / f"{slot}.mp4"
    if src.exists():
        jobs.append((slot, src, slot))
for it in cfg["media"].get("custom") or []:
    mid = it.get("media_id")
    src = BASE / "assets" / "custom" / f"{mid}.mp4"
    if src.exists():
        jobs.append((it["id"], src, mid))

for key, src, media_id in jobs:
    meta = media.transcode(src, media_id, fps=media.CONTENT_FPS)
    meta["loop"] = "loop"
    p = media.media_dir(media_id) / "meta.json"
    p.write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")
    print("%-16s -> %s frames @ %sfps (%.1fs)" % (key, meta["frames"], meta["fps"], time.time() - t0))

# 3) 回写配置里的帧数/帧率
cfg = load_config()
for slot, it in (cfg["media"].get("weather") or {}).items():
    mp = media.media_dir(slot) / "meta.json"
    if mp.exists():
        m = json.loads(mp.read_text(encoding="utf-8"))
        it.update({"frames": m["frames"], "fps": m["fps"], "duration": m["duration"],
                   "created_at": m["created_at"], "thumb": f"/admin/api/thumb/{slot}",
                   "media_id": slot, "name": slot})
for it in cfg["media"].get("custom") or []:
    mp = media.media_dir(it["media_id"]) / "meta.json"
    if mp.exists():
        m = json.loads(mp.read_text(encoding="utf-8"))
        it.update({"frames": m["frames"], "fps": m["fps"], "duration": m["duration"],
                   "created_at": m["created_at"], "thumb": f"/admin/api/thumb/{it['media_id']}"})
save_config(cfg)
print("done in %.1fs" % (time.time() - t0))
