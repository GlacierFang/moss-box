"""媒体管线：ffmpeg 抽帧 → 320×240 JPEG 帧序列 + 每帧灯色索引（lights.bin）。"""
import json
import math
import re
import shutil
import subprocess
import time
from pathlib import Path
import io

from PIL import Image

from .config import DATA, ZONES

W, H = 320, 240
CONTENT_FPS = 20   # 素材内容帧率（转码一次，输出帧率由后台可调）
DEFAULT_FPS = CONTENT_FPS
DEFAULT_QFACTOR = 3
LIGHTS_BYTES = len(ZONES) * 3  # 30


def media_dir(media_id):
    return DATA / "media" / media_id


def probe(path):
    """ffprobe: 时长 / 宽高。失败返回 None。"""
    try:
        out = subprocess.run(
            ["ffprobe", "-v", "error", "-select_streams", "v:0",
             "-show_entries", "stream=width,height,nb_frames:format=duration",
             "-of", "json", str(path)],
            capture_output=True, text=True, timeout=30).stdout
        d = json.loads(out)
        st = (d.get("streams") or [{}])[0]
        dur = float((d.get("format") or {}).get("duration") or 0)
        return {"width": int(st.get("width") or 0), "height": int(st.get("height") or 0),
                "duration": dur}
    except Exception:
        return None


def _zone_colors(img):
    """从 320×240 帧算 6 栏的平均色（整列），返回 18 字节。"""
    small = img.convert("RGB").resize((60, 45), Image.BILINEAR)
    px = small.load()
    out = bytearray()

    def mean(x0, y0, x1, y1):
        r = g = b = n = 0
        for y in range(y0, y1):
            for x in range(x0, x1):
                pr, pg, pb = px[x, y]
                r += pr; g += pg; b += pb; n += 1
        n = n or 1
        return bytes((round(r / n), round(g / n), round(b / n)))

    # 物理上灯珠 0 在最右、5 在最左 → strip0 对应画面最右一栏，往左依次 strip1..strip5
    # 取整列平均（顶部一条在夜景里全是黑天空，取出来近乎黑）
    for i in range(6):
        col = 5 - i
        out += mean(col * 10, 0, (col + 1) * 10, 45)   # strip0..5（整列，右→左）
    return bytes(out)


def transcode(src, media_id, fps=CONTENT_FPS, q=DEFAULT_QFACTOR, reset=True):
    """把 MP4 转成 320×240 JPEG 帧序列 + lights.bin + thumb.jpg。返回 meta。"""
    src = Path(src)
    out = media_dir(media_id)
    frames_dir = out / "frames"
    if reset and out.exists():
        shutil.rmtree(out)
    frames_dir.mkdir(parents=True, exist_ok=True)

    vf = (f"scale={W}:{H}:force_original_aspect_ratio=increase,"
          f"crop={W}:{H},fps={fps}")
    cmd = ["ffmpeg", "-y", "-loglevel", "error", "-i", str(src),
           "-vf", vf, "-q:v", str(q), str(frames_dir / "frame_%05d.jpg")]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=1800)
    if proc.returncode != 0:
        raise RuntimeError(f"ffmpeg 失败: {proc.stderr[-2000:]}")

    frames = sorted(frames_dir.glob("frame_*.jpg"))
    if not frames:
        raise RuntimeError("ffmpeg 没有产出任何帧")

    lights = bytearray()
    for fp in frames:
        with Image.open(fp) as im:
            lights += _zone_colors(im)

    (out / "lights.bin").write_bytes(bytes(lights))
    with Image.open(frames[0]) as im:
        im.resize((160, 120), Image.BILINEAR).save(out / "thumb.jpg", quality=80)

    dur = len(frames) / fps
    meta = {"id": media_id, "frames": len(frames), "fps": fps,
            "duration": round(dur, 2), "quality": q,
            "zones": ZONES, "lights_file": "lights.bin",
            "created_at": time.time()}
    (out / "meta.json").write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")
    return meta


_PLACEHOLDER_THUMB = None


def placeholder_thumb():
    # 素材缺失时的灰色占位缩略图（避免前端 404 噪声）
    global _PLACEHOLDER_THUMB
    if _PLACEHOLDER_THUMB is None:
        from PIL import ImageDraw
        img = Image.new("RGB", (160, 120), (24, 28, 32))
        d = ImageDraw.Draw(img)
        d.rectangle([0, 0, 159, 119], outline=(60, 66, 72))
        d.text((52, 55), "no preview", fill=(120, 128, 136))
        buf = io.BytesIO()
        img.save(buf, "JPEG", quality=80)
        _PLACEHOLDER_THUMB = buf.getvalue()
    return _PLACEHOLDER_THUMB


def load_lights(media_id):
    p = media_dir(media_id) / "lights.bin"
    if not p.exists():
        return b""
    return p.read_bytes()


def frame_bytes(media_id, idx):
    """读第 idx 帧 JPEG 字节（idx 0 起）；越界返回 None。"""
    # ★ ffmpeg 的 frame_%05d 是 1 起：idx 0 ↔ frame_00001.jpg
    p = media_dir(media_id) / "frames" / f"frame_{idx + 1:05d}.jpg"
    if not p.exists():
        return None
    return p.read_bytes()


def proxy_bytes(media_id, idx, q=0, blur=0.0):
    """代理帧：把原帧用低质量（可选低通模糊）重编码，设备端 JPEG 解码更快 → 实际出画更高。

    q=0 表示不代理（返回原帧）。结果缓存在 media/<id>/proxy_q<q>[_b<blur>]/ 下，只生成一次。
    """
    if not q:
        return frame_bytes(media_id, idx)
    src = media_dir(media_id) / "frames" / f"frame_{idx + 1:05d}.jpg"
    if not src.exists():
        return None
    tag = f"proxy_q{int(q)}" + (f"_b{str(blur).replace('.', '')}" if blur else "")
    dst_dir = media_dir(media_id) / tag
    dst = dst_dir / src.name
    if dst.exists():
        try:
            return dst.read_bytes()
        except OSError:
            pass
    try:
        from PIL import Image
        img = Image.open(src).convert("RGB")
        if blur > 0:
            w, h = img.size
            small = img.resize((max(1, int(w * blur)), max(1, int(h * blur))), Image.BILINEAR)
            img = small.resize((w, h), Image.BILINEAR)
        buf = io.BytesIO()
        img.save(buf, format="JPEG", quality=int(q))
        data = buf.getvalue()
        dst_dir.mkdir(parents=True, exist_ok=True)
        tmp = dst.with_suffix(".tmp")
        tmp.write_bytes(data)
        tmp.replace(dst)
        return data
    except Exception:
        return frame_bytes(media_id, idx)


def set_loop_order(media_id, loop):
    """仅记录在 meta（帧序列本身不变，顺序由播放引擎决定）。"""
    p = media_dir(media_id) / "meta.json"
    meta = json.loads(p.read_text(encoding="utf-8"))
    meta["loop"] = loop
    p.write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")
    return meta
