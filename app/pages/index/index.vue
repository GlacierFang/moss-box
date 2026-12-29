<template>
  <view class="page">
    <view class="hd" :style="{ paddingTop: statusBarH + 18 + 'px' }">
      <view class="hd-l">
        <view class="ttl">景盒</view>
        <view class="sub">播放 · 灯光编排 · 作息与地区</view>
      </view>
      <view class="hd-r">
        <view class="dot" :class="online ? 'on' : 'off'"></view>
        <view class="mute" :class="{ on: muted }" @tap="toggleMute">{{ muted ? '已息屏' : '息屏' }}</view>
      </view>
    </view>

    <view v-if="err" class="errcard">{{ err }}</view>

    <!-- 播放素材：点选切换 -->
    <view class="card">
      <view class="cap">播放 <text class="cap-v">{{ playLabel }}</text></view>
      <view class="diag">
        <text class="diag-t">入口</text>
        <text v-for="d in diags" :key="d.base" class="diag-i" :class="{ on: d.ok }">{{ d.tag }} {{ d.ok ? '✓' : '✗' }}</text>
        <text class="diag-i" @tap="runDiag">重测</text>
      </view>
      <view class="pickwrap">
        <view class="pickbtn" :class="{ on: mode === 'weather' }" @tap="switchWeather">实时天气</view>
        <view v-for="(c, i) in customs" :key="c.id" class="pickbtn" :class="{ on: mode === 'custom' && c.id === playId }" @tap="pickCustom(c.id)">{{ c.name || c.id }}</view>
      </view>
      <view v-if="!customs.length" class="hint">还没有自定义视频（到后台「素材库」上传）</view>
    </view>

    <!-- 灯光编排 -->
    <view class="card">
      <view class="cap">灯光编排 <text class="cap-v">6 颗灯珠（0–5，0 在最右）</text></view>
      <view v-for="(l, i) in lamps" :key="i" class="lamp">
        <view class="lamp-h">
          <text class="lamp-n">灯珠 {{ i }}</text>
          <view class="seg4">
            <view v-for="t in roleTypes" :key="t.k" class="seg4-i" :class="{ on: l.type === t.k }" @tap="setRole(i, t.k)">{{ t.t }}</view>
          </view>
        </view>
        <view class="lamp-b" v-if="l.type === 'fixed'">
          <view class="chipwrap" @tap="openColor('lamp', i)">
            <view class="chip" :style="{ background: rgbCss(l.color) }"></view>
            <text class="chip-t">颜色 {{ hexOf(l.color) }}</text>
          </view>
        </view>
      </view>
    </view>

    <!-- 全局灯光参数 -->
    <view class="card">
      <view class="cap">全局灯光参数</view>
      <view class="sl">
        <view class="sl-h"><text>吸色平滑</text><text class="v">{{ damping.toFixed(2) }}</text></view>
        <slider :value="damping" :min="0.02" :max="0.30" :step="0.01" :show-value="false" activeColor="#6B9E78" backgroundColor="#2A3038" block-color="#E8ECEF" block-size="20" @change="onDamping"/>
      </view>
      <view class="sl">
        <view class="sl-h"><text>颜色鲜艳度</text><text class="v">{{ saturation.toFixed(2) }}</text></view>
        <slider :value="saturation" :min="0.5" :max="2" :step="0.05" :show-value="false" activeColor="#6B9E78" backgroundColor="#2A3038" block-color="#E8ECEF" block-size="20" @change="onSat"/>
      </view>
      <view class="sl">
        <view class="sl-h"><text>氛围灯最高亮度</text><text class="v">{{ brightnessMax }}</text></view>
        <slider :value="brightnessMax" :min="0" :max="255" :step="1" :show-value="false" activeColor="#6B9E78" backgroundColor="#2A3038" block-color="#E8ECEF" block-size="20" @change="onBmax"/>
      </view>
      <view class="sl">
        <view class="sl-h"><text>白光主灯亮度</text><text class="v">{{ whiteBrightness }}</text></view>
        <slider :value="whiteBrightness" :min="0" :max="255" :step="1" :show-value="false" activeColor="#D9A05B" backgroundColor="#2A3038" block-color="#E8ECEF" block-size="20" @change="onWhiteBrightness"/>
      </view>
      <view class="chipwrap" @tap="openColor('white')">
        <view class="chip" :style="{ background: rgbCss(whiteColor) }"></view>
        <text class="chip-t">白光主灯颜色 {{ hexOf(whiteColor) }}</text>
      </view>
    </view>

    <!-- 地区 -->
    <view class="card">
      <view class="cap">地区</view>
      <view class="cur">{{ loc.name }} <text class="cur-coord">{{ locCoord }}</text></view>
      <view class="row">
        <input class="inp" :value="geoQuery" placeholder="搜城市，如：杭州" confirm-type="search" @input="onGeoInput" @confirm="searchGeo"/>
        <view class="btn" @tap="searchGeo">{{ geoBusy ? '…' : '搜索' }}</view>
      </view>
      <view v-if="geoResults.length" class="geo-list">
        <view v-for="(g, i) in geoResults" :key="i" class="geo-i" @tap="pickGeo(g)">
          <text>{{ g.name }}</text>
          <text class="geo-sub">{{ g.admin1 || '' }} {{ g.country || '' }}</text>
        </view>
      </view>
      <view v-else-if="geoSearched" class="hint">没有匹配的城市</view>
      <view class="btn ghost" @tap="refreshWeather">刷新天气</view>
    </view>

    <!-- 白光作息 -->
    <view class="card">
      <view class="cap">白光作息 <text class="cap-v">时间按北京时间</text></view>
      <view class="row">
        <picker class="fld-p" mode="time" :value="white.start" @change="onWhiteStart">
          <view class="fld"><text class="lbl">开灯</text><text class="val">{{ white.start }}</text></view>
        </picker>
        <picker class="fld-p" mode="time" :value="white.end" @change="onWhiteEnd">
          <view class="fld"><text class="lbl">关灯</text><text class="val">{{ white.end }}</text></view>
        </picker>
      </view>
      <view class="row">
        <view class="fld">
          <text class="lbl">缓亮（分）</text>
          <input class="num" type="number" :value="white.fade_in_min" @blur="onFade('in', $event)"/>
        </view>
        <view class="fld">
          <text class="lbl">缓暗（分）</text>
          <input class="num" type="number" :value="white.fade_out_min" @blur="onFade('out', $event)"/>
        </view>
      </view>
    </view>

    <!-- 夜间压暗 -->
    <view class="card">
      <view class="cap">夜间压暗策略</view>
      <view class="row">
        <picker class="fld-p" mode="time" :value="night.start" @change="onNightStart">
          <view class="fld"><text class="lbl">起</text><text class="val">{{ night.start }}</text></view>
        </picker>
        <picker class="fld-p" mode="time" :value="night.end" @change="onNightEnd">
          <view class="fld"><text class="lbl">止</text><text class="val">{{ night.end }}</text></view>
        </picker>
      </view>
      <view class="row">
        <view class="fld">
          <text class="lbl">背光比例</text>
          <input class="num" type="digit" :value="night.screen_scale" @blur="onNightNum('screen_scale', $event)"/>
        </view>
        <view class="fld">
          <text class="lbl">氛围倍率</text>
          <input class="num" type="digit" :value="night.ambient_scale" @blur="onNightNum('ambient_scale', $event)"/>
        </view>
      </view>
      <view class="row swrow">
        <text class="sw-t">深夜自动息屏</text>
        <switch :checked="night.screen_off" color="#6B9E78" @change="onNightScreenOff"/>
      </view>
    </view>

    <!-- 颜色面板 -->
    <view v-if="colorOpen" class="mask" @tap="closeColor">
      <view class="sheet" @tap.stop>
        <view class="sheet-h">{{ colorTitle }}</view>
        <view class="pvbar" :style="{ background: rgbCss(colorDraft) }"></view>
        <view class="swatches">
          <view v-for="(c, i) in presets" :key="i" class="sw" :style="{ background: rgbCss(c) }" @tap="pickPreset(c)"></view>
        </view>
        <view class="sl">
          <view class="sl-h"><text>R</text><text class="v">{{ colorDraft[0] }}</text></view>
          <slider :value="colorDraft[0]" :min="0" :max="255" :step="1" :show-value="false" activeColor="#C25B5B" backgroundColor="#2A3038" block-color="#E8ECEF" block-size="20" @change="onDraft(0, $event)"/>
        </view>
        <view class="sl">
          <view class="sl-h"><text>G</text><text class="v">{{ colorDraft[1] }}</text></view>
          <slider :value="colorDraft[1]" :min="0" :max="255" :step="1" :show-value="false" activeColor="#5FA36B" backgroundColor="#2A3038" block-color="#E8ECEF" block-size="20" @change="onDraft(1, $event)"/>
        </view>
        <view class="sl">
          <view class="sl-h"><text>B</text><text class="v">{{ colorDraft[2] }}</text></view>
          <slider :value="colorDraft[2]" :min="0" :max="255" :step="1" :show-value="false" activeColor="#5B7FC2" backgroundColor="#2A3038" block-color="#E8ECEF" block-size="20" @change="onDraft(2, $event)"/>
        </view>
        <view class="row">
          <view class="btn ghost" @tap="closeColor">取消</view>
          <view class="btn" @tap="applyColor">确定</view>
        </view>
      </view>
    </view>
  </view>
</template>

<script>
import api from '../../common/api.js'


export default {
  data() {
    return {
      statusBarH: 0,
      online: false,
      muted: false,
      mode: 'weather',
      customIndex: 0,
      playId: '',        // 当前正在播的自定义素材 id（custom:<id>）
      diags: [],          // 入口诊断：[{base,tag,ok,ms}]
      playName: '',
      customs: [],
      err: '',
      roleTypes: [
        { k: 'white', t: '白光' },
        { k: 'fixed', t: '固定色' },
        { k: 'ambient', t: '吸色' },
        { k: 'off', t: '关' }
      ],
      lamps: [
        { type: 'ambient', color: [127, 127, 127] },
        { type: 'ambient', color: [127, 127, 127] },
        { type: 'ambient', color: [127, 127, 127] },
        { type: 'ambient', color: [127, 127, 127] },
        { type: 'ambient', color: [127, 127, 127] },
        { type: 'ambient', color: [127, 127, 127] }
      ],
      damping: 0.12,
      saturation: 1.0,
      brightnessMax: 255,
      whiteBrightness: 255,
      whiteColor: [255, 220, 170],
      loc: { name: '', lat: 0, lon: 0 },
      white: { start: '07:00', end: '22:00', fade_in_min: 15, fade_out_min: 15 },
      night: { start: '23:00', end: '07:00', screen_scale: 0.4, ambient_scale: 0.6, screen_off: false },
      geoQuery: '',
      geoResults: [],
      geoSearched: false,
      geoBusy: false,
      colorOpen: false,
      colorTarget: 'lamp',
      colorIdx: 0,
      colorDraft: [127, 127, 127],
      presets: [
        [255, 255, 255], [255, 220, 170], [255, 170, 80], [255, 90, 30],
        [255, 40, 40], [255, 60, 150], [160, 60, 220], [60, 80, 255],
        [40, 140, 255], [40, 200, 220], [60, 220, 120], [120, 255, 60],
        [230, 230, 120], [120, 200, 255], [200, 120, 80], [40, 40, 40]
      ],
      timer: null,
      rev: null
    }
  },
  onLoad() {
    try {
      const info = uni.getSystemInfoSync()
      this.statusBarH = info.statusBarHeight || 0
    } catch (e) {}
    this.boot()
  },
  onShow() {
    // 回到前台刷新一次素材列表（后台新上传的视频立刻能点到）
    if (this.rev !== null || this.customs.length) { this.loadConfig(); this.poll(); }
  },
  onUnload() {
    if (this.timer) clearInterval(this.timer)
  },
  computed: {
    locCoord() {
      if (!this.loc.lat && !this.loc.lon) return ''
      return '(' + Number(this.loc.lat).toFixed(2) + ', ' + Number(this.loc.lon).toFixed(2) + ')'
    },
    colorTitle() {
      return this.colorTarget === 'white' ? '白光主灯颜色' : ('灯珠 ' + this.colorIdx + ' 颜色')
    },
    playLabel() {
      const nm = this.playName || ''
      return (this.mode === 'custom' ? '自定义' : '实时天气') + (nm ? ' · ' + nm : '')
    }
  },
  methods: {
    boot() {
      api.detect().then(() => {
        api.refreshLanIp()
        this.loadConfig()
        this.poll()
        this.runDiag()
        this.timer = setInterval(() => { this.poll() }, 2000)
      })
    },
    loadConfig() {
      api.call('/api/config').then((r) => {
        const cfg = (r && r.config) || {}
        this.customs = ((cfg.media || {}).custom) || []
        const lp = cfg.lamps || {}
        const roles = lp.roles || []
        const next = []
        for (let i = 0; i < 6; i++) {
          const r0 = roles[i] || { type: 'off' }
          const t = r0.type || 'off'
          next.push({
            type: t === 'white' || t === 'fixed' || t === 'ambient' || t === 'off' ? t : 'off',
            color: (r0.color && r0.color.length === 3) ? r0.color.slice(0, 3) : [127, 127, 127]
          })
        }
        this.lamps = next
        if (lp.damping != null) this.damping = lp.damping
        if (lp.saturation != null) this.saturation = lp.saturation
        if (lp.brightness_max != null) this.brightnessMax = lp.brightness_max
        if (lp.white_brightness != null) this.whiteBrightness = lp.white_brightness
        if (lp.white_color && lp.white_color.length === 3) this.whiteColor = lp.white_color.slice(0, 3)
        const w = lp.white || {}
        this.white = {
          start: w.start || this.white.start,
          end: w.end || this.white.end,
          fade_in_min: w.fade_in_min != null ? w.fade_in_min : this.white.fade_in_min,
          fade_out_min: w.fade_out_min != null ? w.fade_out_min : this.white.fade_out_min
        }
        const n = lp.night || {}
        this.night = {
          start: n.start || this.night.start,
          end: n.end || this.night.end,
          screen_scale: n.screen_scale != null ? n.screen_scale : this.night.screen_scale,
          ambient_scale: n.ambient_scale != null ? n.ambient_scale : this.night.ambient_scale,
          screen_off: !!n.screen_off
        }
        const loc = cfg.location || {}
        this.loc = { name: loc.name || '', lat: loc.lat || 0, lon: loc.lon || 0 }
        if (r && r.rev != null) this.rev = r.rev
        this.err = ''
      }).catch(() => {
        this.err = '连不上景盒，检查网络或入口地址'
      })
    },
    runDiag() {
      api.diag().then((list) => {
        this.diags = list.map(function (d) {
          var tag = d.base.indexOf('ruohan.site') >= 0 ? '公网' : '局域网'
          return { base: d.base, tag: tag, ok: d.ok, ms: d.ms }
        })
      })
    },
    poll() {
      api.call('/api/state').then((s) => {
        this.online = !!(s && s.devices)
        this.muted = !!(s && s.muted)
        if (s) {
          this.mode = s.mode || 'weather'
          this.customIndex = Number(s.custom_index) || 0
          this.playName = s.play_name || ''
          // ★ 用服务端 play_key（custom:<id>）判断当前在播哪个素材：
          //   不靠下标对齐 —— 列表顺序一变（后台 ↑↓ 调序 / 增删）下标就错位了
          var pk = s.play_key || ''
          this.playId = pk.indexOf('custom:') === 0 ? pk.slice(7) : ''
        }
        if (s && s.cfg_rev != null) {
          if (this.rev === null) this.rev = s.cfg_rev
          else if (s.cfg_rev !== this.rev && !this.colorOpen) {
            this.rev = s.cfg_rev
            this.loadConfig()
          }
        }
        this.err = ''
      }).catch(() => {
        this.online = false
        this.err = '连不上景盒，检查网络或入口地址'
      })
    },
    saveLamps(patch) {
      return api.call('/api/config', { method: 'PUT', data: { lamps: patch } }).catch(() => {})
    },
    rolesPayload() {
      return this.lamps.map((l) => {
        if (l.type === 'ambient') return { type: 'ambient' }
        if (l.type === 'fixed') return { type: 'fixed', color: l.color.slice(0, 3) }
        return { type: l.type }
      })
    },
    setRole(i, t) {
      if (this.lamps[i].type === t) return
      this.$set(this.lamps, i, {
        type: t,
        color: this.lamps[i].color || [127, 127, 127]
      })
      this.saveLamps({ roles: this.rolesPayload() })
    },
    onDamping(e) {
      const v = Number(e.detail.value)
      this.damping = v
      this.saveLamps({ damping: v })
    },
    onSat(e) {
      const v = Number(e.detail.value)
      this.saturation = v
      this.saveLamps({ saturation: v })
    },
    onBmax(e) {
      const v = Number(e.detail.value)
      this.brightnessMax = v
      this.saveLamps({ brightness_max: v })
    },
    onWhiteBrightness(e) {
      const v = Number(e.detail.value)
      this.whiteBrightness = v
      this.saveLamps({ white_brightness: v })
    },
    openColor(target, idx) {
      this.colorTarget = target
      this.colorIdx = idx || 0
      const src = target === 'white' ? this.whiteColor : this.lamps[idx].color
      this.colorDraft = [Number(src[0]) || 0, Number(src[1]) || 0, Number(src[2]) || 0]
      this.colorOpen = true
    },
    closeColor() {
      this.colorOpen = false
    },
    pickPreset(c) {
      this.colorDraft = [c[0], c[1], c[2]]
    },
    onDraft(ch, e) {
      const v = Number(e.detail.value)
      const arr = this.colorDraft.slice()
      arr[ch] = v
      this.colorDraft = arr
    },
    applyColor() {
      const c = this.colorDraft.slice(0, 3)
      if (this.colorTarget === 'white') {
        this.whiteColor = c
        this.saveLamps({ white_color: c })
      } else {
        const i = this.colorIdx
        const lamp = this.lamps[i]
        this.$set(this.lamps, i, { type: lamp.type, color: c })
        this.saveLamps({ roles: this.rolesPayload() })
      }
      this.colorOpen = false
    },
    onWhiteStart(e) {
      this.white.start = e.detail.value
      this.saveLamps({ white: { start: e.detail.value } })
    },
    onWhiteEnd(e) {
      this.white.end = e.detail.value
      this.saveLamps({ white: { end: e.detail.value } })
    },
    onFade(which, e) {
      let v = parseInt(e.detail.value, 10)
      if (isNaN(v)) v = 0
      if (v < 0) v = 0
      if (v > 120) v = 120
      if (which === 'in') {
        this.white.fade_in_min = v
        this.saveLamps({ white: { fade_in_min: v } })
      } else {
        this.white.fade_out_min = v
        this.saveLamps({ white: { fade_out_min: v } })
      }
    },
    onNightStart(e) {
      this.night.start = e.detail.value
      this.saveLamps({ night: { start: e.detail.value } })
    },
    onNightEnd(e) {
      this.night.end = e.detail.value
      this.saveLamps({ night: { end: e.detail.value } })
    },
    onNightNum(key, e) {
      let v = parseFloat(e.detail.value)
      if (isNaN(v)) v = key === 'screen_scale' ? 0.4 : 0.6
      if (v < 0) v = 0
      if (v > 1) v = 1
      if (key === 'screen_scale') this.night.screen_scale = v
      else this.night.ambient_scale = v
      const patch = {}
      patch[key] = v
      this.saveLamps({ night: patch })
    },
    onNightScreenOff(e) {
      this.night.screen_off = !!e.detail.value
      this.saveLamps({ night: { screen_off: this.night.screen_off } })
    },
    onGeoInput(e) {
      this.geoQuery = e.detail.value
    },
    searchGeo() {
      const q = (this.geoQuery || '').trim()
      if (!q || this.geoBusy) return
      this.geoBusy = true
      this.geoSearched = false
      api.call('/api/weather/geocode', { method: 'POST', data: { q: q }, timeout: 20000 }).then((r) => {
        this.geoResults = (r && r.results) || []
        this.geoSearched = true
        this.geoBusy = false
      }).catch(() => {
        this.geoResults = []
        this.geoSearched = true
        this.geoBusy = false
        uni.showToast({ title: '搜索失败', icon: 'none' })
      })
    },
    pickGeo(g) {
      this.loc = { name: g.name, lat: g.lat, lon: g.lon }
      this.geoResults = []
      this.geoQuery = ''
      this.geoSearched = false
      api.call('/api/config', { method: 'PUT', data: { location: { name: g.name, lat: g.lat, lon: g.lon, timezone: g.timezone || 'Asia/Shanghai' } } }).then(() => {
        return api.call('/api/weather/refresh', { method: 'POST', data: {}, timeout: 20000 })
      }).then(() => {
        uni.showToast({ title: '已切换地区', icon: 'none' })
      }).catch(() => {
        uni.showToast({ title: '切换失败', icon: 'none' })
      })
    },
    refreshWeather() {
      uni.showToast({ title: '刷新中…', icon: 'none' })
      api.call('/api/weather/refresh', { method: 'POST', data: {}, timeout: 20000 }).then(() => {
        uni.showToast({ title: '天气已刷新', icon: 'none' })
      }).catch(() => {
        uni.showToast({ title: '刷新失败', icon: 'none' })
      })
    },
    toggleMute() {
      const next = !this.muted
      api.call('/api/runtime', { method: 'POST', data: { muted: next } }).then(() => {
        this.muted = next
      }).catch(() => {
        uni.showToast({ title: '操作失败', icon: 'none' })
      })
    },
    switchWeather() {
      api.call('/api/runtime', { method: 'POST', data: { mode: 'weather' } }).then(() => {
        this.poll()
      }).catch(() => {
        uni.showToast({ title: '操作失败', icon: 'none' })
      })
    },
    pickCustom(cid) {
      const item = (this.customs || []).filter(function (c) { return c.id === cid; })[0]
      api.call('/api/runtime', { method: 'POST', data: { mode: 'custom', custom_id: cid } }).then(() => {
        this.poll()
        uni.showToast({ title: '已切到 ' + ((item && item.name) || cid), icon: 'none' })
      }).catch((e) => {
        uni.showToast({ title: '切换失败：' + ((e && e.message) || '未知错误'), icon: 'none' })
      })
    },
    rgbCss(c) {
      return 'rgb(' + c[0] + ',' + c[1] + ',' + c[2] + ')'
    },
    hexOf(c) {
      return '#' + c.map((v) => ('0' + Number(v).toString(16)).slice(-2)).join('').toUpperCase()
    }
  }
}
</script>

<style scoped>
.page { padding: 0 16px calc(40px + env(safe-area-inset-bottom)); }
.hd { display: flex; align-items: flex-end; justify-content: space-between; padding: 26px 2px 14px; }
.ttl { font-size: 22px; font-weight: 600; letter-spacing: 1px; }
.sub { font-size: 11px; color: #8A94A0; margin-top: 3px; }
.hd-r { display: flex; align-items: center; }
.dot { width: 14rpx; height: 14rpx; border-radius: 50%; margin-right: 12rpx; }
.dot.on { background: #6B9E78; }
.dot.off { background: #555; }
.mute { font-size: 13px; padding: 10rpx 22rpx; border-radius: 999rpx; border: 1px solid #2A3038; color: #8A94A0; background: #181C20; }
.mute.on { color: #0F1115; background: #D9A05B; border-color: #D9A05B; font-weight: 600; }
.errcard { background: #3a2424; border: 1px solid #8a3a3a; color: #ffb3b3; font-size: 12px; border-radius: 12px; padding: 12rpx 16rpx; margin-bottom: 12px; }
.card { background: #181C20; border: 1px solid #2A3038; border-radius: 12px; padding: 14px; margin-bottom: 12px; }
.cap { font-size: 12px; color: #8A94A0; margin-bottom: 6px; }
.cap-v { color: #6b7480; float: right; font-size: 11px; }
.lamp { border-top: 1px solid #232a30; padding: 12rpx 0; }
.lamp:first-of-type { border-top: none; }
.lamp-h { display: flex; align-items: center; justify-content: space-between; }
.lamp-n { font-size: 14px; }
.seg4 { display: flex; }
.seg4-i { font-size: 12px; padding: 8rpx 18rpx; margin-left: 8rpx; border-radius: 8rpx; border: 1px solid #2A3038; color: #8A94A0; background: #101418; }
.seg4-i.on { color: #0F1115; background: #6B9E78; border-color: #6B9E78; font-weight: 600; }
.lamp-b { margin-top: 10rpx; }
.chipwrap { display: inline-flex; align-items: center; }
.chip { width: 34rpx; height: 34rpx; border-radius: 8rpx; border: 1px solid #2A3038; margin-right: 12rpx; }
.chip-t { font-size: 12px; color: #8A94A0; }
.sl { margin-top: 4px; }
.sl-h { display: flex; justify-content: space-between; font-size: 12px; color: #8A94A0; }
.sl-h .v { color: #E8ECEF; }
.row { display: flex; margin-top: 10rpx; }
.fld { flex: 1; background: #101418; border: 1px solid #2A3038; border-radius: 10rpx; padding: 14rpx 16rpx; margin-right: 10rpx; }
.fld:last-child { margin-right: 0; }
.fld-p { flex: 1; margin-right: 10rpx; }
.fld-p:last-child { margin-right: 0; }
.lbl { font-size: 11px; color: #8A94A0; }
.val { display: block; font-size: 19px; margin-top: 4px; }
.num { display: block; font-size: 19px; margin-top: 4px; color: #E8ECEF; height: 34px; }
.cur { font-size: 15px; margin-bottom: 6rpx; }
.cur-coord { font-size: 11px; color: #8A94A0; }
.inp { flex: 1; background: #101418; border: 1px solid #2A3038; border-radius: 10rpx; padding: 0 16rpx; height: 64rpx; font-size: 14px; color: #E8ECEF; margin-right: 10rpx; }
.btn { padding: 0 28rpx; height: 64rpx; line-height: 64rpx; font-size: 14px; border-radius: 10rpx; background: #6B9E78; color: #0F1115; font-weight: 600; }
.btn.ghost { background: transparent; border: 1px solid #2A3038; color: #8A94A0; text-align: center; margin-top: 10rpx; font-weight: 400; }
.geo-list { margin-top: 10rpx; }
.geo-i { padding: 14rpx 12rpx; border: 1px solid #2A3038; border-radius: 10rpx; margin-top: 8rpx; font-size: 14px; background: #101418; }
.geo-sub { font-size: 11px; color: #6b7480; margin-left: 10rpx; }
.hint { font-size: 12px; color: #6b7480; margin-top: 10rpx; }
.pickwrap { display: flex; flex-wrap: wrap; margin-top: 14rpx; }
.pickbtn { padding: 0 24rpx; height: 60rpx; line-height: 60rpx; font-size: 13px; border-radius: 999rpx; background: #1b2028; border: 1px solid #2A3038; color: #8A94A0; margin: 0 12rpx 12rpx 0; }
.pickbtn.on { background: #6B9E78; border-color: #6B9E78; color: #0F1115; font-weight: 600; }
.diag { display: flex; flex-wrap: wrap; align-items: center; margin-top: 10rpx; }
.diag-t { font-size: 11px; color: #6b7480; margin-right: 12rpx; }
.diag-i { font-size: 11px; color: #8A94A0; border: 1px solid #2A3038; border-radius: 999rpx; padding: 2rpx 12rpx; margin-right: 10rpx; }
.diag-i.on { color: #6B9E78; border-color: #6B9E78; }
.swrow { align-items: center; justify-content: space-between; }
.sw-t { font-size: 14px; }
.mask { position: fixed; left: 0; right: 0; top: 0; bottom: 0; background: rgba(0,0,0,0.55); z-index: 99; display: flex; align-items: flex-end; }
.sheet { background: #181C20; border: 1px solid #2A3038; border-radius: 18px 18px 0 0; padding: 20px 18px calc(20px + env(safe-area-inset-bottom)); width: 100%; box-sizing: border-box; }
.sheet-h { font-size: 15px; font-weight: 600; margin-bottom: 12rpx; }
.pvbar { height: 56rpx; border-radius: 10rpx; border: 1px solid #2A3038; margin-bottom: 14rpx; }
.swatches { display: flex; flex-wrap: wrap; margin-bottom: 6rpx; }
.sw { width: 72rpx; height: 72rpx; border-radius: 12rpx; margin: 0 12rpx 12rpx 0; border: 1px solid #2A3038; }
</style>
