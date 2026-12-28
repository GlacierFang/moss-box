"""天气：Open-Meteo 取数、Geocoding、WMO 分类、日出日落时段划分。
当前温度/天气现象优先用中国天气网实测（d1.weather.com.cn sk_2d）——Open-Meteo 的 current 是数值预报模型值，
国内常常偏低好几度；实测拿不到时退回 Open-Meteo 的 code。"""
import json
import os
import re
import time
import urllib.parse
import urllib.request
from datetime import datetime, timedelta, timezone
from pathlib import Path

TZ_CN = timezone(timedelta(hours=8))

WMO_CATEGORY = [
    (0, "sunny"),
    (1, "cloudy"), (2, "cloudy"),
    (3, "overcast"), (45, "overcast"), (48, "overcast"),
    (51, "rain"), (53, "rain"), (55, "rain"), (56, "rain"), (57, "rain"),
    (61, "rain"), (63, "rain"), (65, "rain"), (66, "rain"), (67, "rain"),
    (80, "rain"), (81, "rain"), (82, "rain"),
    (71, "snow"), (73, "snow"), (75, "snow"), (77, "snow"), (85, "snow"), (86, "snow"),
    (95, "storm"), (96, "storm"), (99, "storm"),
]

WEATHER_CN = {"sunny": "晴", "cloudy": "多云", "overcast": "阴/雾",
              "rain": "雨", "storm": "雷暴", "snow": "雪"}
PERIOD_CN = {"dawn": "晨", "day": "昼", "dusk": "昏", "night": "夜"}


def wmo_category(code):
    try:
        c = int(code)
    except (TypeError, ValueError):
        return "cloudy"
    best = "cloudy"
    for lo, cat in WMO_CATEGORY:
        if c == lo:
            return cat
        if c >= lo:
            best = cat
    return best


def geocode(q, count=8):
    url = ("https://geocoding-api.open-meteo.com/v1/search?"
           + urllib.parse.urlencode({"name": q, "count": count, "language": "zh",
                                     "format": "json"}))
    req = urllib.request.Request(url, headers={"User-Agent": "moss-box/0.1"})
    with urllib.request.urlopen(req, timeout=15) as r:
        data = json.loads(r.read().decode("utf-8"))
    out = []
    for it in data.get("results") or []:
        out.append({"name": it.get("name"), "country": it.get("country"),
                    "admin1": it.get("admin1"), "lat": it.get("latitude"),
                    "lon": it.get("longitude"), "timezone": it.get("timezone") or "Asia/Shanghai"})
    return out


# ---------- 中国天气网实测（当前温度 / 天气现象）----------
_CITY_FILE = Path(__file__).resolve().parent.parent / "data" / "citydata.js"
_CITY_MAP = None  # name -> areaid


def _load_city_map():
    global _CITY_MAP
    if _CITY_MAP is not None:
        return _CITY_MAP
    m = {}
    try:
        txt = _CITY_FILE.read_text(encoding="utf-8")
        node = json.loads(txt.split("=", 1)[1].strip())

        def walk(nd):
            if not isinstance(nd, dict):
                return
            if "AREAID" in nd:
                nm = nd.get("NAMECN")
                if nm and nm not in m:
                    m[nm] = nd["AREAID"]
                return
            for v in nd.values():
                walk(v)
        walk(node)
    except Exception:
        m = {}
    _CITY_MAP = m
    return m


def find_area_id(name):
    """城市名 -> 中国天气网 AREAID（101xxxxxx）；找不到返回 None。"""
    if not name:
        return None
    return _load_city_map().get(str(name).strip())


def fetch_cn_obs(areaid):
    """中国天气网当前实况：温度/天气现象/风/湿度/空气质量。"""
    url = "https://d1.weather.com.cn/sk_2d/%s.html" % areaid
    req = urllib.request.Request(url, headers={
        "User-Agent": "Mozilla/5.0", "Referer": "https://www.weather.com.cn/"})
    with urllib.request.urlopen(req, timeout=15) as r:
        txt = r.read().decode("utf-8", "ignore")
    mm = re.search(r"=\s*(\{.*\})", txt, re.S)
    if not mm:
        return None
    d = json.loads(mm.group(1))
    try:
        temp = float(d.get("temp"))
    except (TypeError, ValueError):
        temp = None
    return {"temp": temp, "weather": d.get("weather") or "", "wind": d.get("WD") or "",
            "windscale": d.get("WS") or "", "humidity": d.get("SD") or "",
            "aqi": d.get("aqi") or "", "time": d.get("time") or "", "areaid": areaid}


def cn_text_category(txt):
    """中国天气网的天气现象文字 -> 我们的 6 类。"""
    s = str(txt or "")
    if not s:
        return None
    if "雷" in s:
        return "storm"
    if "雪" in s:
        return "snow"
    if "雨" in s:
        return "rain"
    if any(k in s for k in ("雾", "霾", "阴", "沙", "尘", "浮")):
        return "overcast"
    if "晴" in s:
        return "sunny"
    if "云" in s:
        return "cloudy"
    return None


def fetch_forecast(lat, lon, timezone_name="Asia/Shanghai", name=None):
    url = ("https://api.open-meteo.com/v1/forecast?"
           + urllib.parse.urlencode({
               "latitude": lat, "longitude": lon,
               "current": "temperature_2m,weather_code",
               "daily": "sunrise,sunset",
               "timezone": timezone_name, "forecast_days": 2}))
    req = urllib.request.Request(url, headers={"User-Agent": "moss-box/0.1"})
    with urllib.request.urlopen(req, timeout=15) as r:
        data = json.loads(r.read().decode("utf-8"))
    cur = data.get("current") or {}
    daily = data.get("daily") or {}
    def first(lst):
        return (lst or [None])[0]
    out = {"code": cur.get("weather_code"), "temp": cur.get("temperature_2m"),
           "sunrise": first(daily.get("sunrise")), "sunset": first(daily.get("sunset")),
           "fetched_at": time.time()}
    # 当前温度/天气现象用中国天气网实测覆盖（模型值偏差大）；拿不到就保留 Open-Meteo 的
    if name:
        try:
            aid = find_area_id(name)
            if aid:
                obs = fetch_cn_obs(aid)
                if obs and obs.get("temp") is not None:
                    out["temp"] = obs["temp"]
                    out["obs_weather"] = obs["weather"]
                    out["obs_time"] = obs["time"]
                    out["obs_wind"] = obs["wind"]
                    out["obs_aqi"] = obs["aqi"]
                    out["area_id"] = aid
                    cat = cn_text_category(obs["weather"])
                    if cat:
                        out["cat"] = cat
        except Exception:
            pass
    return out


def _parse_hhmm(s):
    try:
        h, m = s.split(":")[:2]
        return int(h) * 60 + int(m)
    except Exception:
        return None


def _parse_iso_local(s):
    """'2026-12-23T07:25' → 北京时间 datetime naive。"""
    if not s:
        return None
    try:
        dt = datetime.fromisoformat(s)
        if dt.tzinfo is None:
            return dt
        return dt.astimezone(TZ_CN).replace(tzinfo=None)
    except Exception:
        return None


def period_at(now, sunrise, sunset):
    """now/sunrise/sunset 为 naive 北京时间 datetime；按文档 7.1 划分晨/昼/昏/夜。"""
    if not sunrise or not sunset:
        h = now.hour
        if 5 <= h < 8:
            return "dawn"
        if 8 <= h < 17:
            return "day"
        if 17 <= h < 20:
            return "dusk"
        return "night"
    dawn_end = sunrise + timedelta(minutes=60)
    dusk_start = sunset - timedelta(minutes=60)
    dusk_end = sunset + timedelta(minutes=30)
    dawn_start = sunrise - timedelta(minutes=30)
    if dawn_start <= now < dawn_end:
        return "dawn"
    if dawn_end <= now < dusk_start:
        return "day"
    if dusk_start <= now < dusk_end:
        return "dusk"
    return "night"


def current_period(cache, now=None):
    now = now or datetime.now(TZ_CN).replace(tzinfo=None)
    sr = _parse_iso_local((cache or {}).get("sunrise"))
    ss = _parse_iso_local((cache or {}).get("sunset"))
    return period_at(now, sr, ss)


def in_window(now_min, start, end):
    """时间窗判断，支持跨午夜（start > end）。"""
    if start is None or end is None:
        return False
    if start <= end:
        return start <= now_min < end
    return now_min >= start or now_min < end


def parse_hhmm(s):
    return _parse_hhmm(s)
