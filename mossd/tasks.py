"""后台转码任务（线程池，不阻塞事件循环）。"""
import logging
import threading
import time

from . import media

log = logging.getLogger("mossd.tasks")


class Jobs:
    def __init__(self):
        self._jobs = {}
        self._lock = threading.Lock()
        self.engine = None

    def bind(self, engine):
        self.engine = engine

    def start(self, job_id, media_id, opts, src, extra=None, fps=10):
        with self._lock:
            self._jobs[job_id] = {"id": job_id, "state": "running", "media_id": media_id,
                                  "started": time.time(), "error": None, "progress": "queued"}
        t = threading.Thread(target=self._run, args=(job_id, media_id, opts, src, extra, fps),
                             daemon=True)
        t.start()

    def _set(self, job_id, **kw):
        with self._lock:
            self._jobs.setdefault(job_id, {}).update(kw)

    def _run(self, job_id, media_id, opts, src, extra, fps):
        try:
            self._set(job_id, progress="ffmpeg 抽帧")
            meta = media.transcode(src, media_id, fps=fps)
            self._set(job_id, progress="写入配置")
            meta["loop"] = opts.get("loop", "loop")
            meta["crossfade"] = opts.get("crossfade", 0.8)
            p = media.media_dir(media_id) / "meta.json"
            import json
            p.write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")
            eng = self.engine
            if eng is not None:
                if extra is not None:
                    item = dict(extra)
                    item.update({"frames": meta["frames"], "fps": meta["fps"],
                                 "duration": meta["duration"],
                                 "media_id": media_id, "thumb": f"/admin/api/thumb/{media_id}"})
                    items = eng.cfg["media"].setdefault("custom", [])
                    items.append(item)
                else:
                    slot = media_id
                    entry = dict(meta)
                    entry["slot"] = slot
                    entry["media_id"] = slot
                    entry["name"] = slot
                    entry["thumb"] = f"/admin/api/thumb/{slot}"
                    eng.cfg["media"].setdefault("weather", {})[slot] = entry
                eng.save_cfg()
            self._set(job_id, state="done", progress="完成", ended=time.time())
            log.info("job %s done", job_id)
        except Exception as e:
            self._set(job_id, state="error", error=str(e), ended=time.time())
            log.exception("job %s failed", job_id)

    def snapshot(self):
        with self._lock:
            return {k: dict(v) for k, v in self._jobs.items()}


jobs = Jobs()
