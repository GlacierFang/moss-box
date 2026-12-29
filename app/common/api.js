/**
 * 入口自动切换：局域网优先，公网兜底；不需要手填地址。
 *  - 局域网： http://<Pi的局域网IP>:18861/admin   （直连，最快）
 *  - 公网：   https://ruohan.site/moss-box        （nginx 映射到 /admin）
 * IP 是 DHCP 会变 → 连上后从 /api/netinfo 取一次当前局域网 IP 存本地，下次直接用。
 */

const PORT = 18861
const DEFAULT_LAN_IP = '192.168.31.193'
const PUBLIC_BASE = 'https://ruohan.site/moss-box'
const PROBE_TIMEOUT = 2500
const REQ_TIMEOUT = 4500

function lanBase(ip) {
  return 'http://' + (ip || DEFAULT_LAN_IP) + ':' + PORT + '/admin'
}

function savedLanIp() {
  try { return uni.getStorageSync('mh_lan_ip') || DEFAULT_LAN_IP } catch (e) { return DEFAULT_LAN_IP }
}

function currentBase() {
  try { return uni.getStorageSync('mh_base') || '' } catch (e) { return '' }
}

function setBase(b) {
  try { uni.setStorageSync('mh_base', b) } catch (e) {}
}

function candidates() {
  const list = []
  const push = (b) => { if (b && list.indexOf(b) < 0) list.push(b) }
  push(currentBase())
  push(lanBase(savedLanIp()))
  push(PUBLIC_BASE)
  return list
}

function probe(base) {
  return new Promise(function (resolve) {
    uni.request({
      url: base + '/api/state',
      method: 'GET',
      timeout: PROBE_TIMEOUT,
      success: function (r) { resolve(r.statusCode === 200) },
      fail: function () { resolve(false) }
    })
  })
}

/** 探测可用入口：并发打，谁先通用谁 */
function detect() {
  const list = candidates()
  return new Promise(function (resolve) {
    let settled = false
    list.forEach(function (b) {
      probe(b).then(function (ok) {
        if (ok && !settled) { settled = true; setBase(b); resolve(b) }
      })
    })
    setTimeout(function () {
      if (!settled) { settled = true; setBase(list[list.length - 1]); resolve(list[list.length - 1]) }
    }, 3200)
  })
}

function raw(base, path, opts) {
  opts = opts || {}
  return new Promise(function (resolve, reject) {
    uni.request({
      url: base + path,
      method: opts.method || 'GET',
      data: opts.data,
      header: { 'Content-Type': 'application/json' },
      timeout: opts.timeout || REQ_TIMEOUT,
      success: function (r) {
        if (r.statusCode >= 200 && r.statusCode < 300) resolve(r.data)
        else reject(new Error('HTTP ' + r.statusCode))
      },
      fail: function (e) { reject(new Error((e && e.errMsg) || 'network error')) }
    })
  })
}

/** 发请求；当前入口失败 → 自动换另一个入口再试一次 */
function call(path, opts) {
  const list = candidates()
  const order = []
  const cur = currentBase()
  if (cur) order.push(cur)
  list.forEach(function (b) { if (order.indexOf(b) < 0) order.push(b) })

  let i = 0
  function next() {
    if (i >= order.length) return Promise.reject(new Error('所有入口都连不上'))
    const base = order[i++]
    setBase(base)
    return raw(base, path, opts).catch(function (err) {
      if (i >= order.length) throw err
      return next()
    })
  }
  return next()
}

/** 顺手记下服务器当前的局域网 IP（IP 变了也能自愈） */
function refreshLanIp() {
  return raw(currentBase(), '/api/netinfo', { timeout: 3000 }).then(function (d) {
    if (d && d.lan_ip) {
      try { uni.setStorageSync('mh_lan_ip', d.lan_ip) } catch (e) {}
    }
    return d
  }).catch(function () { return null })
}

/** 入口诊断：逐个探候选入口，返回 [{base, ok, ms}]，用于界面显示「哪个入口能用」 */
function diag() {
  const list = candidates()
  return Promise.all(list.map(function (b) {
    const t0 = Date.now()
    return probe(b).then(function (ok) {
      return { base: b, ok: ok, ms: Date.now() - t0 }
    })
  }))
}

export default {
  detect: detect,
  call: call,
  refreshLanIp: refreshLanIp,
  diag: diag,
  base: currentBase,
  lanBase: lanBase,
  PUBLIC_BASE: PUBLIC_BASE
}
