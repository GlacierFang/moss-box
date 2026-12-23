"""天气：Open-Meteo 取数、Geocoding、WMO 分类、日出日落时段划分。"""
import json
import re
import time
import urllib.parse
import urllib.request
from datetime import datetime, timedelta, timezone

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


def fetch_forecast(lat, lon, timezone_name="Asia/Shanghai"):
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
    return {"code": cur.get("weather_code"), "temp": cur.get("temperature_2m"),
            "sunrise": first(daily.get("sunrise")), "sunset": first(daily.get("sunset")),
            "fetched_at": time.time()}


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
