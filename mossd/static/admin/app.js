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
  var dl = st.device_list || [];
  if (dl.length) {
    var d0 = dl[0];
    var fwTxt = d0.fw ? ('固件 ' + d0.fw) : '固件未上报';
    var ackTxt = d0.ack_ok ? 'ack 正常' : '未响应 ack（固件可能过旧，请重烧最新固件）';
    el('devtext').textContent = '设备在线 ×' + st.devices + ' · ' + fwTxt + ' · ' + ackTxt;
  }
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
  // 物理上灯珠 0 在最右 → 模拟条按 5,4,3,2,1,0 从左到右画（0 在最右）
  (st.lamps || []).map(function (c, i) { return { c: c, i: i }; }).reverse().forEach(function (o) {
    var c = o.c, i = o.i;
    html += '<div class="lamp" style="background:' + rgb(c) + ';box-shadow:0 0 10px ' + rgb(c) + '"><span>' + i + '</span></div>';
  });
  el('simlamps').innerHTML = html;
  el('preview').src = API + '/preview.jpg?t=' + Date.now();
  renderPick();
  if (S.st.jobs) el('jobs').textContent = Object.keys(S.st.jobs).map(function (k) { var j = S.st.jobs[k]; return k + ' · ' + j.state + ' · ' + (j.error || j.progress || ''); }).join('\n');
  var jobs = S.st.jobs || {};
  var running = Object.keys(jobs).some(function (k) { return jobs[k].state === 'running'; });
  if (running && !mediaPolling) {
    mediaPolling = true;
    setTimeout(function () { mediaPolling = false; loadMedia(); }, 3000);
  }
}
var mediaPolling = false;

var syncRev = null, syncBusy = false, syncPending = false;
function isEditing() {
  var a = document.activeElement;
  if (!a) return false;
  var tag = (a.tagName || '').toUpperCase();
  return tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT';
}
// 另一端（手机 App）改了配置 → 这里自动重读，保证两边显示一致
function syncIfChanged() {
  if (S.st && S.st.cfg_rev != null) {
    if (syncRev === null) syncRev = S.st.cfg_rev;
    else if (S.st.cfg_rev !== syncRev) syncPending = true;
  }
  if (!syncPending || syncBusy) return;
  if (isEditing()) return;  // 用户正在输入，别打断
  syncPending = false;
  syncBusy = true;
  jget(API + '/config').then(function (c) {
    S.cfg = c.config;
    syncRev = (c.rev != null ? c.rev : (S.st && S.st.cfg_rev));
    renderLamps();
    if (S.media) renderMedia();
  }).catch(function () {}).then(function () { syncBusy = false; });
}

async function refresh() {
  try {
    S.st = await jget(API + '/state');
    syncIfChanged();
    renderStatus();
  } catch (e) {}
}

function renderMedia() {
  var m = S.media; if (!m) return;
  if (S.cfg && S.cfg.media) {
    var fps = String(S.cfg.media.fps || 15);
    if (el('m-fps').querySelector('option[value="' + fps + '"]')) el('m-fps').value = fps;
  }
  var cl = '';
  (m.custom || []).forEach(function (it, i) {
    cl += '<div class="ccard"><img src="' + API + '/thumb/' + esc(it.media_id) + '?v=' + (it.created_at || it.frames || 0) + '" alt="">' +
      '<div class="row"><input value="' + esc(it.name) + '" data-cname="' + it.id + '" style="flex:1;min-width:80px"></div>' +
      '<div class="row"><button data-cup="' + it.id + '">↑</button><button data-cdown="' + it.id + '">↓</button>' +
      '<button data-cdel="' + it.id + '">删</button></div>' +
      '<div class="hint">' + (it.frames || 0) + ' 帧 / ' + (it.fps || 0) + 'fps</div></div>';
  });
  el('clist').innerHTML = cl || '<div class="hint">暂无自定义素材</div>';
  renderPick();

  el('clist').querySelectorAll('[data-cname]').forEach(function (inp) {
    inp.onchange = async function () { await jpost(API + '/media/custom/' + inp.dataset.cname, {name: inp.value}); loadMedia(); };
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

var roleState = null;

// 把卡片上当前控件的值收回本地状态（切换角色会重绘卡片，先保住未保存的输入）
function collectLampInputs() {
  if (!roleState) return;
  for (var i = 0; i < 6; i++) {
    var t = el('lampcfg').querySelector('[data-ltype="' + i + '"]');
    if (!t) continue;
    var cur = roleState[i] || {type: 'off'};
    cur.type = t.value;
    var cl = el('lampcfg').querySelector('[data-lcolor="' + i + '"]');
    if (cl) cur.color = fromHex(cl.value);
    roleState[i] = cur;
  }
}

// 每个灯珠卡片只显示当前角色真正用得上的控件：
// 画面吸色 → 吸色区下拉；固定色 → 色块；白光主灯 / 关闭 → 不显示二级控件
function renderLampCards() {
  var html = '';
  for (var i = 0; i < 6; i++) {
    var r = roleState[i] || {type: 'off'};
    html += '<div class="lcard"><h4>灯珠 ' + i + '</h4>';
    html += '<select data-ltype="' + i + '">' + ['ambient','white','fixed','off'].map(function (t) {
      var nm = {ambient:'画面吸色', white:'白光主灯', fixed:'固定色', off:'关闭'}[t];
      return '<option value="' + t + '"' + (r.type === t ? ' selected' : '') + '>' + nm + '</option>';
    }).join('') + '</select>';
    if (r.type === 'fixed') {
      html += '<div class="row"><input type="color" data-lcolor="' + i + '" value="' + toHex(r.color || [127,127,127]) + '"></div>';
    }
    html += '</div>';
  }
  el('lampcfg').innerHTML = html;
  el('lampcfg').querySelectorAll('[data-ltype]').forEach(function (sel) {
    sel.onchange = function () {
      collectLampInputs();
      var i = Number(sel.dataset.ltype);
      var cur = roleState[i] || {type: 'off'};
      cur.type = sel.value;
      if (cur.type === 'fixed' && !cur.color) cur.color = [127, 127, 127];
      roleState[i] = cur;
      renderLampCards();
    };
  });
}

function renderLamps() {
  if (!S.cfg) return;
  var lp = S.cfg.lamps;
  roleState = JSON.parse(JSON.stringify(lp.roles || []));
  renderLampCards();
  el('lp-damp').value = lp.damping; el('lp-sat').value = lp.saturation; el('lp-bmax').value = lp.brightness_max;
  updateLampOuts();
  S.cfg.lamps.white = S.cfg.lamps.white || {};
  el('w-start').value = lp.white.start || '07:00'; el('w-end').value = lp.white.end || '22:00';
  el('w-fi').value = lp.white.fade_in_min; el('w-fo').value = lp.white.fade_out_min;
  el('w-color').value = toHex(lp.white_color || [255,220,170]);
  el('lp-wbrt').value = (lp.white_brightness == null ? 255 : lp.white_brightness);
  updateLampOuts();
  el('n-start').value = lp.night.start || '23:00'; el('n-end').value = lp.night.end || '07:00';
  el('n-ss').value = lp.night.screen_scale; el('n-as').value = lp.night.ambient_scale;
  el('n-off').checked = !!lp.night.screen_off;
  el('geo-cur').textContent = '当前地区：' + S.cfg.location.name + ' (' + S.cfg.location.lat + ', ' + S.cfg.location.lon + ')';
  renderDevice();
}

function renderDevice() {
  if (!S.cfg) return;
  var d = S.cfg.device || {};
  el('dv-rot').value = String(d.rot == null ? 1 : d.rot);
  el('dv-inv').value = String(d.invert ? 1 : 0);
  el('dv-rgb').value = String(d.rgb_order ? 1 : 0);
  el('dv-ledord').value = (d.led_order || 'GRB').toUpperCase() === 'RGB' ? 'RGB' : 'GRB';
  el('dv-ledbrt').value = (d.led_brightness == null ? 200 : d.led_brightness);
  el('dv-ledbrt-out').textContent = el('dv-ledbrt').value;
  el('dv-proxy').value = String(d.proxy_q == null ? 10 : d.proxy_q);
}
el('dv-ledbrt').oninput = function () { el('dv-ledbrt-out').textContent = el('dv-ledbrt').value; };
el('dv-save').onclick = async function () {
  var res = await jpost(API + '/config', {device: {
    rot: Number(el('dv-rot').value), invert: Number(el('dv-inv').value), rgb_order: Number(el('dv-rgb').value),
    led_order: el('dv-ledord').value, led_brightness: Number(el('dv-ledbrt').value),
    proxy_q: Number(el('dv-proxy').value)
  }}, 'PUT');
  if (!res.ok) { alert(res.error || '保存失败'); return; }
  S.cfg = res.config;
  renderDevice();
  toast('已下发到设备');
}
function updateLampOuts() {
  var d = Number(el('lp-damp').value), s = Number(el('lp-sat').value), b = Number(el('lp-bmax').value);
  var dname = d <= 0.06 ? '很平滑' : d <= 0.14 ? '平滑' : d <= 0.22 ? '偏快' : '很快';
  el('lp-damp-out').textContent = d.toFixed(2) + '（' + dname + '）';
  el('lp-sat-out').textContent = s.toFixed(2);
  el('lp-bmax-out').textContent = String(b);
  el('lp-wbrt-out').textContent = String(el('lp-wbrt').value);
}
el('lp-damp').oninput = updateLampOuts;
el('lp-sat').oninput = updateLampOuts;
el('lp-bmax').oninput = updateLampOuts;
el('lp-wbrt').oninput = updateLampOuts;
function toHex(c) { return '#' + c.map(function (v) { return ('0' + Math.round(v).toString(16)).slice(-2); }).join(''); }
function fromHex(h) { return [1,3,5].map(function (i) { return parseInt(h.slice(i, i + 2), 16); }); }

el('lp-save').onclick = async function () {
  collectLampInputs();
  var roles = [];
  for (var i = 0; i < 6; i++) {
    var cur = roleState[i] || {type: 'off'};
    var r = {type: cur.type};
    if (cur.type === 'fixed') r.color = cur.color || [127, 127, 127];
    roles.push(r);
  }
  var payload = {lamps: {roles: roles, damping: Number(el('lp-damp').value), saturation: Number(el('lp-sat').value), brightness_max: Number(el('lp-bmax').value), white_color: fromHex(el('w-color').value), white_brightness: Number(el('lp-wbrt').value)}};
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
    white: {start: el('w-start').value, end: el('w-end').value, fade_in_min: Number(el('w-fi').value), fade_out_min: Number(el('w-fo').value)},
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

// 播放素材点选：点哪个播哪个（不再用「下一个」盲切）
async function pickMaterial(idx, cid) {
  if (idx < 0) { await jpost(API + '/runtime', {mode: 'weather'}); }
  else { await jpost(API + '/runtime', {mode: 'custom', custom_id: cid}); }   // 按 id 选，不按下标
  refresh();
}
var pickSig = '';
function renderPick() {
  var wrap = el('picklist'); if (!wrap) return;
  var items = (S.media && S.media.custom) || [];
  var st = S.st || {};
  var mode = st.mode || 'weather';
  var cur = Number(st.custom_index || 0);
  var pk = st.play_key || '';
  var playId = pk.indexOf('custom:') === 0 ? pk.slice(7) : '';
  // 只在内容真的变了才重绘（状态每秒刷新一次，别把按钮打散）
  var sig = mode + '|' + cur + '|' + items.map(function (it) { return it.id + ':' + it.name; }).join(',');
  if (sig === pickSig) return;
  pickSig = sig;
  var html = '<button class="pickbtn' + (mode === 'weather' ? ' on' : '') + '" data-pick="-1">实时天气</button>';
  items.forEach(function (it, i) {
    var on = (mode === 'custom' && it.id === playId);   // 按 id 判断，不靠下标
    html += '<button class="pickbtn' + (on ? ' on' : '') + '" data-pick="' + i + '" data-cid="' + esc(it.id) + '">' + esc(it.name || it.id) + '</button>';
  });
  wrap.innerHTML = html;
  wrap.querySelectorAll('[data-pick]').forEach(function (b) {
    b.onclick = function () { pickMaterial(Number(b.dataset.pick), b.dataset.cid); };
  });
  var now = el('picknow');
  if (now) {
    var cur2 = items.filter(function (it) { return it.id === playId; })[0];
    now.textContent = (mode === 'custom' && cur2) ? (cur2.name || cur2.id) : '实时天气';
  }
}
el('btn-muted').onclick = async function () { await jpost(API + '/runtime', {muted: !(S.st && S.st.muted)}); refresh(); };
el('m-fps-save').onclick = async function () {
  var res = await jpost(API + '/config', {media: {fps: Number(el('m-fps').value)}}, 'PUT');
  if (!res.ok) { alert(res.error || '保存失败'); return; }
  S.cfg = res.config;
  flash('已保存');
};
var toastTimer = null;
function toast(msg, ms) {
  var t = el('toast');
  if (!t) { alert(msg); return; }
  t.textContent = msg;
  t.classList.remove('hidden');
  if (toastTimer) clearTimeout(toastTimer);
  toastTimer = setTimeout(function () { t.classList.add('hidden'); }, ms || 2600);
}

// 等转码任务结束：结束即刷新素材列表（上传接口立即返回，素材要等转码完才入列）
function waitJob(jobId) {
  var tries = 0;
  var t = setInterval(function () {
    tries += 1;
    jget(API + '/state').then(function (st) {
      var j = ((st || {}).jobs || {})[jobId];
      if (j && (j.state === 'done' || j.state === 'error')) {
        clearInterval(t);
        if (j.state === 'done') {
          loadMedia();
          toast('转码完成，已加入素材库');
        } else {
          toast('转码失败：' + (j.error || '未知错误'));
        }
      } else if (tries > 120) {
        clearInterval(t);
        toast('转码超时，请刷新页面查看');
      }
    }).catch(function () {});
  }, 1500);
}

// 上传走 XHR：能显示进度，且失败时给出可读提示（隧道抖动会回 502 非 JSON）
function uploadWithProgress(url, fd, onProgress) {
  return new Promise(function (resolve, reject) {
    var xhr = new XMLHttpRequest();
    xhr.open('POST', url);
    xhr.upload.onprogress = function (e) {
      if (e.lengthComputable && onProgress) onProgress(Math.round(e.loaded / e.total * 100));
    };
    xhr.onload = function () {
      var j = null;
      try { j = JSON.parse(xhr.responseText); } catch (e) { j = null; }
      if (xhr.status >= 200 && xhr.status < 300 && j && j.ok) { resolve(j); return; }
      var msg = (j && j.error) ? j.error : ('HTTP ' + xhr.status);
      if (xhr.status === 502 || xhr.status === 504 || xhr.status === 0) {
        msg += '（公网隧道 ruohan.site 不稳定或超时；请重试，或改用局域网直连 http://192.168.31.193:18861/admin/ ）';
      }
      reject(new Error(msg));
    };
    xhr.onerror = function () {
      reject(new Error('网络中断（多半是公网隧道抖动）；请重试，或改用局域网直连 http://192.168.31.193:18861/admin/'));
    };
    xhr.ontimeout = function () { reject(new Error('上传超时')); };
    xhr.send(fd);
  });
}

el('cu-upload').onclick = async function () {
  var f = el('cu-file').files[0];
  if (!f) { alert('请选择 MP4'); return; }
  if (f.size > 60 * 1024 * 1024) { alert('文件超过 60MB，请先压缩再上传（隧道限速 10Mbps）'); return; }
  var btn = el('cu-upload');
  var fd = new FormData();
  fd.append('file', f);
  fd.append('name', el('cu-name').value);
  btn.disabled = true;
  btn.textContent = '上传中 0%';
  try {
    var res = await uploadWithProgress(API + '/media/custom/upload', fd, function (pct) { btn.textContent = '上传中 ' + pct + '%'; });
    el('cu-name').value = ''; el('cu-file').value = '';
    toast('已上传，正在转码（几秒）…');
    if (res && res.job) waitJob(res.job);
    else loadMedia();
  } catch (e) {
    alert('上传失败：' + e.message);
  } finally {
    btn.disabled = false;
    btn.textContent = '上传';
  }
};

async function loadAll() {
  try {
    var cfgRes = await jget(API + '/config');
    S.cfg = cfgRes.config;
    if (cfgRes.rev != null) syncRev = cfgRes.rev;
    S.media = await jget(API + '/media');
    S.st = await jget(API + '/state');
    if (S.st && S.st.cfg_rev != null) syncRev = S.st.cfg_rev;
    renderStatus(); renderMedia(); renderLamps();
  } catch (e) { console.error(e); }
}
loadAll();
setInterval(refresh, 1000);
