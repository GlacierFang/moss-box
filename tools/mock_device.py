#!/usr/bin/env python3
"""模拟 ESP32-C3 设备：连 /device 收帧，校验 19B 头 + JPEG 完整性，打印统计。

用法:
  python3 tools/mock_device.py ws://127.0.0.1:18861/device --seconds 5
  python3 tools/mock_device.py --click single_click   # 连上后发一次按键事件
"""
import argparse
import asyncio
import json
import sys
import time

sys.path.insert(0, "/mnt/openclaw/.openclaw/workspace/vendor")
import websockets  # noqa: E402


async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("url", nargs="?", default="ws://127.0.0.1:18861/device")
    ap.add_argument("--seconds", type=float, default=5.0)
    ap.add_argument("--click", default="", help="single_click / double_click / long_press")
    args = ap.parse_args()

    n = 0
    jpeg_ok = 0
    jpeg_bad = 0
    light_only = 0
    bytes_total = 0
    t0 = time.time()
    last_report = t0

    async with websockets.connect(args.url, max_size=1 << 22) as ws:
        print("connected", args.url, flush=True)
        if args.click:
            await ws.send(json.dumps({"event": "button", "action": args.click}))
            print("sent button", args.click, flush=True)
        while time.time() - t0 < args.seconds:
            try:
                msg = await asyncio.wait_for(ws.recv(), timeout=2.0)
            except asyncio.TimeoutError:
                print("no frame in 2s", flush=True)
                continue
            if isinstance(msg, str):
                print("text:", msg, flush=True)
                continue
            n += 1
            bytes_total += len(msg)
            await ws.send(json.dumps({"event": "ack"}))  # 画完即 ack，服务端才发下一帧
            if not isinstance(msg, (bytes, bytearray)) or len(msg) < 19:
                print("BAD frame len", len(msg), flush=True)
                continue
            if len(msg) == 19:
                light_only += 1
            else:
                payload = msg[19:]
                if payload[:2] == b"\xff\xd8" and payload[-2:] == b"\xff\xd9":
                    jpeg_ok += 1
                else:
                    jpeg_bad += 1
            if time.time() - last_report >= 1.0:
                hdr = list(msg[0:19])
                print("t=%.1fs frames=%d bl=%d lamp0=%s last=%dB ok=%d bad=%d light=%d" % (
                    time.time() - t0, n, hdr[0], hdr[1:4], len(msg), jpeg_ok, jpeg_bad, light_only), flush=True)
                last_report = time.time()
    dt = max(time.time() - t0, 0.001)
    print("SUMMARY frames=%d fps=%.1f avg=%.0fB jpeg_ok=%d jpeg_bad=%d light_only=%d" % (
        n, n / dt, bytes_total / max(n, 1), jpeg_ok, jpeg_bad, light_only))
    return 0 if (n > 0 and jpeg_bad == 0) else 1


if __name__ == "__main__":
    raise SystemExit(asyncio.run(main()))
