#!/usr/bin/env python3
"""把 moss-box/assets 下的 MP4 批量转码进素材库（幂等：已存在且帧数一致则跳过）。"""
import json
import sys
from pathlib import Path

BASE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(BASE))
sys.path.insert(0, "/mnt/openclaw/.openclaw/workspace/vendor")

from mossd import config, media  # noqa: E402

WEATHER = ["sunny", "cloudy", "overcast", "rain", "storm", "snow"]
PERIODS = ["dawn", "day", "dusk", "night"]

CUSTOM_NAMES = {
    "custom_cyber_rain": "赛博雨夜",
    "custom_snail": "蜗牛",
    "custom_nebula": "星云",
    "custom_aurora": "极光",
    "custom_mushrooms_day": "蘑菇（日）",
    "custom_spores": "孢子",
    "custom_fireflies": "萤火虫",
    "custom_mushrooms_glow": "发光蘑菇",
}


def main():
    cfg = config.load_config()
    only = sys.argv[1] if len(sys.argv) > 1 else None
    wdir = config.ASSETS / "weather"
    for slot in [f"{c}_{p}" for c in WEATHER for p in PERIODS]:
        if only and only != slot:
            continue
        src = wdir / f"{slot}.mp4"
        if not src.exists():
            continue
        meta_p = media.media_dir(slot) / "meta.json"
        if meta_p.exists():
            try:
                if json.loads(meta_p.read_text()).get("frames"):
                    print("skip", slot); continue
            except Exception:
                pass
        print("transcode", slot, flush=True)
        meta = media.transcode(src, slot)
        meta["loop"] = "crossfade"
        meta["crossfade"] = 0.8
        meta["slot"] = slot
        meta["media_id"] = slot
        meta["name"] = slot
        meta["thumb"] = f"/admin/api/thumb/{slot}"
        meta_p.write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")
        cfg["media"]["weather"][slot] = meta
        config.save_config(cfg)

    cdir = config.ASSETS / "custom"
    for src in sorted(cdir.glob("*.mp4")):
        mid = src.stem
        if only and only != mid:
            continue
        meta_p = media.media_dir(mid) / "meta.json"
        if not meta_p.exists():
            print("transcode", mid, flush=True)
            meta = media.transcode(src, mid)
            meta["loop"] = "loop"
            meta["crossfade"] = 0.8
            meta["media_id"] = mid
            meta_p.write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")
        else:
            meta = json.loads(meta_p.read_text())
        cid = mid.replace("custom_", "")
        if not any(it["id"] == cid for it in cfg["media"]["custom"]):
            cfg["media"]["custom"].append({
                "id": cid, "name": CUSTOM_NAMES.get(mid, mid),
                "media_id": mid, "loop": meta.get("loop", "loop"),
                "crossfade": meta.get("crossfade", 0.8),
                "frames": meta.get("frames"), "fps": meta.get("fps"),
                "duration": meta.get("duration"),
                "thumb": f"/admin/api/thumb/{mid}",
            })
            config.save_config(cfg)
    print("done")


if __name__ == "__main__":
    main()
