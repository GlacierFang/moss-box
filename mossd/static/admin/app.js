'use strict';
var API = new URL('api', document.baseURI).href.replace(/\/+$/, '');
var S = { cfg: null, media: null, st: null };

function el(id) { return document.getElementById(id); }
function esc(s) { return String(s == null ? '' : s).replace(/[&<>"']/g, function (c) { return ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'})[c]; }); }
async function jget(u) { var r = await fetch(u, {cache: 'no-store'}); return r.json(); }
async function jpost(u, body, method) {
  var r = await fetch(u, {method: method || 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify(body || {})});
  return r.json();
}

var ZONES = [['strip0','横条0'],['strip1','横条1'],['strip2','横条2'],['strip3','横条3'],['strip4','横条4'],['strip5','横条5'],['left','左'],['center','中'],['right','右'],['top','顶部']];
var WCN = {sunny:'晴',cloudy:'多云',overcast:'阴/雾',rain:'雨',storm:'雷暴',snow:'雪'};
var PCN = {dawn:'晨',day:'昼',dusk:'昏',night:'夜'};

document.querySelectorAll('#tabs button').forEach(function (b) {
  b.onclick = function () {
    document.querySelectorAll('#tabs button').forEach(function (x) { x.classList.remove('active'); });
    b.classList.add('active');
    document.querySelectorAll('.tab').forEach(function (t) { t.classList.add('hidden'); });
    el('tab-' + b.dataset.tab).classList.remove('hidden');
  };
});

function rgb(c) { return 'rgb(' + c.map(Math.round).join(',') + ')'; }

function renderStatus() {
  var st = S.st; if (!st) return;
  el('devtext').textContent = st.devices > 0 ? ('设备在线 ×' + st.devices) : '设备离线';
  el('devdot').className = 'dot ' + (st.devices > 0 ? 'on' : 'off');
  var w = st.weather || {};
  el('statusbar').innerHTML =
    '城市：<b>' + esc(st.location) + '</b> · 天气：<b>' + esc(w.category_cn || '-') + '</b> ' + esc(w.temp == null ? '' : w.temp + '°C') +
    ' · 时段：<b>' + esc(w.period_cn || '-') + '</b><br>' +
    '日出 ' + esc((w.sunrise || '').replace('T', ' ')) + ' · 日落 ' + esc((w.sunset || '').replace('T', ' ')) +
    ' · 当前播放：<b>' + esc(st.play_key || '-') + '</b>' + (st.muted ? ' · <b style="color:var(--warm)">已息屏</b>' : '') +
    (st.night ? ' · 夜间压暗中' : '') + '<br>' +
    '白光系数 ' + st.white_factor + ' · 背光 ' + st.backlight + ' · 帧 ' + st.frame_bytes + 'B';
  var html = '';
  (st.lamps || []).forEach(function (c, i) {
    html += '<div class="lamp" style="background:' + rgb(c) + ';box-shadow:0 0 10px ' + rgb(c) + '"><span>' + i + '</span></div>';
  });
  el('simlamps').innerHTML = html;
  el('preview').src = API + '/preview.jpg?t=' + Date.now();
  if (S.st.jobs) el('jobs').textContent = Object.keys(S.st.jobs).map(function (k) { var j = S.st.jobs[k]; return k + ' · ' + j.state + ' · ' + (j.error || j.progress || ''); }).join('\n');
  var jobs = S.st.jobs || {};
  var running = Object.keys(jobs).some(function (k) { return jobs[k].state === 'running'; });
  if (running && !mediaPolling) {
    mediaPolling = true;
    setTimeout(function () { mediaPolling = false; loadMedia(); }, 3000);
  }
}
var mediaPolling = false;

async function refresh() {
  try {
    S.st = await jget(API + '/state');
    renderStatus();
  } catch (e) {}
}

function renderMedia() {
  var m = S.media; if (!m) return;
  var CATS = ['sunny','cloudy','overcast','rain','storm','snow'];
  var PERS = ['dawn','day','dusk','night'];
  var grid = '<div class="whead"></div>' + PERS.map(function (p) { return '<div class="whead">' + PCN[p] + '</div>'; }).join('');
  CATS.forEach(function (cat) {
    grid += '<div class="whead">' + WCN[cat] + '</div>';
    PERS.forEach(function (per) {
      var cell = null;
      for (var i = 0; i < m.weather.length; i++) {
        if (m.weather[i].category === cat && m.weather[i].period === per) { cell = m.weather[i]; break; }
      }
      if (!cell) { grid += '<div class="wcell"></div>'; return; }
      var it = cell.item;
      grid += '<div class="wcell">';
      if (it && it.frames) {
        grid += '<img src="' + API + '/thumb/' + esc(it.media_id || it.slot) + '?v=' + (it.created_at || it.frames || 0) + '" alt="">';
        grid += '<div>' + it.frames + ' 帧 / ' + it.fps + 'fps</div>';
        grid += '<div class="row"><select data-wloop="' + cell.slot + '">' + loopOpts(it.loop) + '</select><button data-wdel="' + cell.slot + '">删</button></div>';
      } else {
        grid += '<div class="empty">空</div>';
      }
      grid += '<input type="file" accept="video/mp4" data-wup="' + cell.slot + '" style="width:100%">';
      grid += '</div>';
    });
  });
  el('wgrid').innerHTML = grid;

  var cl = '';
  (m.custom || []).forEach(function (it, i) {
    cl += '<div class="ccard"><img src="' + API + '/thumb/' + esc(it.media_id) + '?v=' + (it.created_at || it.frames || 0) + '" alt="">' +
      '<div class="row"><input value="' + esc(it.name) + '" data-cname="' + it.id + '" style="flex:1;min-width:80px"></div>' +
      '<div class="row"><select data-cloop="' + it.id + '">' + loopOpts(it.loop) + '</select>' +
      '<button data-cup="' + it.id + '">↑</button><button data-cdown="' + it.id + '">↓</button>' +
      '<button data-cdel="' + it.id + '">删</button></div>' +
      '<div class="hint">' + (it.frames || 0) + ' 帧 / ' + (it.fps || 0) + 'fps</div></div>';
  });
  el('clist').innerHTML = cl || '<div class="hint">暂无自定义素材</div>';

  el('wgrid').querySelectorAll('input[type=file]').forEach(function (inp) {
    inp.onchange = async function () {
      if (!inp.files[0]) return;
      var fd = new FormData(); fd.append('file', inp.files[0]); fd.append('loop', 'crossfade');
      var r = await fetch(API + '/media/weather/' + inp.dataset.wup + '/upload', {method: 'POST', body: fd});
      var j = await r.json(); if (!j.ok) alert(j.error || '上传失败');
      loadMedia();
    };
  });
  el('wgrid').querySelectorAll('[data-wdel]').forEach(function (b) {
    b.onclick = async function () { if (!confirm('删除该槽位？')) return; await jpost(API + '/media/weather/' + b.dataset.wdel, {}, 'DELETE'); loadMedia(); };
  });
  el('wgrid').querySelectorAll('[data-wloop]').forEach(function (s) {
    s.onchange = async function () {
      var it = (S.cfg.media.weather || {})[s.dataset.wloop]; if (!it) return;
      it.loop = s.value; await jpost(API + '/config', {media: {weather: (function(){ var o={}; o[s.dataset.wloop]=it; return o; })()}}, 'PUT');
      loadMedia();
    };
  });
  el('clist').querySelectorAll('[data-cname]').forEach(function (inp) {
    inp.onchange = async function () { await jpost(API + '/media/custom/' + inp.dataset.cname, {name: inp.value}); loadMedia(); };
  });
  el('clist').querySelectorAll('[data-cloop]').forEach(function (s) {
    s.onchange = async function () { await jpost(API + '/media/custom/' + s.dataset.cloop, {loop: s.value}); loadMedia(); };
  });
  el('clist').querySelectorAll('[data-cdel]').forEach(function (b) {
    b.onclick = async function () { if (!confirm('删除该自定义主题？')) return; await jpost(API + '/media/custom/' + b.dataset.cdel, {}, 'DELETE'); loadMedia(); };
  });
  el('clist').querySelectorAll('[data-cup]').forEach(function (b) {
    b.onclick = function () { moveCustom(b.dataset.cup, -1); };
  });
  el('clist').querySelectorAll('[data-cdown]').forEach(function (b) {
    b.onclick = function () { moveCustom(b.dataset.cdown, 1); };
  });
}
function loopOpts(v) {
  v = v || 'loop';
  var opts = [['loop','直接循环'],['pingpong','往返'],['crossfade','淡入淡出']];
  return opts.map(function (o) { return '<option value="' + o[0] + '"' + (o[0] === v ? ' selected' : '') + '>' + o[1] + '</option>'; }).join('');
}
async function moveCustom(id, d) {
  var arr = (S.media.custom || []).map(function (it) { return it.id; });
  var i = arr.indexOf(id); if (i < 0) return;
  var j = i + d; if (j < 0 || j >= arr.length) return;
  arr[i] = arr[j]; arr[j] = id;
  await jpost(API + '/media/custom/reorder/all', {order: arr});
  loadMedia();
}

async function loadMedia() {
  S.cfg = (await jget(API + '/config')).config;
  S.media = await jget(API + '/media');
  renderMedia();
}

function renderLamps() {
  if (!S.cfg) return;
  var lp = S.cfg.lamps;
  var html = '';
  for (var i = 0; i < 6; i++) {
    var r = (lp.roles || [])[i] || {type: 'off'};
    html += '<div class="lcard"><h4>灯珠 ' + i + '</h4>';
    html += '<select data-ltype="' + i + '">' + ['ambient','white','fixed','off'].map(function (t) {
      var nm = {ambient:'画面吸色', white:'白光主灯', fixed:'固定色', off:'关闭'}[t];
      return '<option value="' + t + '"' + (r.type === t ? ' selected' : '') + '>' + nm + '</option>';
    }).join('') + '</select>';
    html += '<div class="row"><select data-lzone="' + i + '">' + ZONES.map(function (z) {
      return '<option value="' + z[0] + '"' + (r.zone === z[0] ? ' selected' : '') + '>吸色区：' + z[1] + '</option>';
    }).join('') + '</select><input type="color" data-lcolor="' + i + '" value="' + toHex(r.color || [127,127,127]) + '"></div>';
    html += '</div>';
  }
  el('lampcfg').innerHTML = html;
  el('lp-damp').value = lp.damping; el('lp-sat').value = lp.saturation; el('lp-bmax').value = lp.brightness_max;
  updateLampOuts();
  S.cfg.lamps.white = S.cfg.lamps.white || {};
  el('w-start').value = lp.white.start || '07:00'; el('w-end').value = lp.white.end || '22:00';
  el('w-fi').value = lp.white.fade_in_min; el('w-fo').value = lp.white.fade_out_min;
  el('w-color').value = toHex(lp.white.color || [255,220,170]);
  el('n-start').value = lp.night.start || '23:00'; el('n-end').value = lp.night.end || '07:00';
  el('n-ss').value = lp.night.screen_scale; el('n-as').value = lp.night.ambient_scale;
  el('n-off').checked = !!lp.night.screen_off;
  el('geo-cur').textContent = '当前地区：' + S.cfg.location.name + ' (' + S.cfg.location.lat + ', ' + S.cfg.location.lon + ')';
}
function updateLampOuts() {
  var d = Number(el('lp-damp').value), s = Number(el('lp-sat').value), b = Number(el('lp-bmax').value);
  var dname = d <= 0.06 ? '很平滑' : d <= 0.14 ? '平滑' : d <= 0.22 ? '偏快' : '很快';
  el('lp-damp-out').textContent = d.toFixed(2) + '（' + dname + '）';
  el('lp-sat-out').textContent = s.toFixed(2);
  el('lp-bmax-out').textContent = String(b);
}
el('lp-damp').oninput = updateLampOuts;
el('lp-sat').oninput = updateLampOuts;
el('lp-bmax').oninput = updateLampOuts;
function toHex(c) { return '#' + c.map(function (v) { return ('0' + Math.round(v).toString(16)).slice(-2); }).join(''); }
function fromHex(h) { return [1,3,5].map(function (i) { return parseInt(h.slice(i, i + 2), 16); }); }

el('lp-save').onclick = async function () {
  var roles = [];
  for (var i = 0; i < 6; i++) {
    var t = el('tab-lamps').querySelector('[data-ltype="' + i + '"]').value;
    var r = {type: t};
    if (t === 'ambient') r.zone = el('tab-lamps').querySelector('[data-lzone="' + i + '"]').value;
    if (t === 'fixed') r.color = fromHex(el('tab-lamps').querySelector('[data-lcolor="' + i + '"]').value);
    roles.push(r);
  }
  var payload = {lamps: {roles: roles, damping: Number(el('lp-damp').value), saturation: Number(el('lp-sat').value), brightness_max: Number(el('lp-bmax').value)}};
  var res = await jpost(API + '/config', payload, 'PUT');
  if (!res.ok) { alert(res.error || '保存失败'); return; }
  S.cfg = res.config;
  renderLamps();
  flash('已保存');
};
function flash(msg) {
  var b = el('lp-save'); if (!b) return;
  var old = b.textContent; b.textContent = msg;
  setTimeout(function () { b.textContent = old; }, 1200);
}

el('sys-save').onclick = async function () {
  var res = await jpost(API + '/config', {lamps: {
    white: {start: el('w-start').value, end: el('w-end').value, fade_in_min: Number(el('w-fi').value), fade_out_min: Number(el('w-fo').value), color: fromHex(el('w-color').value)},
    night: {start: el('n-start').value, end: el('n-end').value, screen_scale: Number(el('n-ss').value), ambient_scale: Number(el('n-as').value), screen_off: el('n-off').checked}
  }}, 'PUT');
  if (!res.ok) alert(res.error || '保存失败');
  loadAll();
};

el('geo-search').onclick = async function () {
  var q = el('geo-q').value.trim(); if (!q) return;
  var res = await jpost(API + '/weather/geocode', {q: q});
  if (!res.ok) { alert(res.error || '搜索失败'); return; }
  el('geo-results').innerHTML = (res.results || []).map(function (r, i) {
    return '<div class="g" data-gi="' + i + '">' + esc(r.name) + ' · ' + esc(r.admin1 || '') + ' ' + esc(r.country || '') + ' (' + r.lat + ', ' + r.lon + ')</div>';
  }).join('') || '<div class="hint">无结果</div>';
  el('geo-results').querySelectorAll('.g').forEach(function (d) {
    d.onclick = async function () {
      var r = res.results[Number(d.dataset.gi)];
      await jpost(API + '/config', {location: {name: r.name, lat: r.lat, lon: r.lon, timezone: r.timezone}}, 'PUT');
      await jpost(API + '/weather/refresh', {});
      loadAll();
    };
  });
};
el('weather-refresh').onclick = async function () { await jpost(API + '/weather/refresh', {}); refresh(); loadMedia(); };

el('btn-weather').onclick = async function () { await jpost(API + '/runtime', {mode: 'weather'}); refresh(); };
el('btn-custom-next').onclick = async function () {
  var n = (S.media && S.media.custom ? S.media.custom.length : 0); if (!n) { alert('还没有自定义素材'); return; }
  var cur = (S.st && S.st.mode === 'custom') ? S.st.custom_index : -1;
  await jpost(API + '/runtime', {mode: 'custom', custom_index: (cur + 1) % n}); refresh();
};
el('btn-muted').onclick = async function () { await jpost(API + '/runtime', {muted: !(S.st && S.st.muted)}); refresh(); };
el('cu-upload').onclick = async function () {
  if (!el('cu-file').files[0]) { alert('请选择 MP4'); return; }
  var fd = new FormData();
  fd.append('file', el('cu-file').files[0]);
  fd.append('name', el('cu-name').value);
  fd.append('loop', el('cu-loop').value);
  var r = await fetch(API + '/media/custom/upload', {method: 'POST', body: fd});
  var j = await r.json(); if (!j.ok) { alert(j.error || '上传失败'); return; }
  el('cu-name').value = ''; el('cu-file').value = '';
  loadMedia();
};

async function loadAll() {
  try {
    S.cfg = (await jget(API + '/config')).config;
    S.media = await jget(API + '/media');
    S.st = await jget(API + '/state');
    renderStatus(); renderMedia(); renderLamps();
  } catch (e) { console.error(e); }
}
loadAll();
setInterval(refresh, 1000);
