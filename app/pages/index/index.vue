<template>
  <view class="page">
    <!-- 顶部：景盒 + 副标题 -->
    <view class="hd" :style="{ paddingTop: statusBarH + 18 + 'px' }">
      <view class="ttl">景盒</view>
      <view class="sub">微缩气象景盒 · 控制端</view>
    </view>

    <!-- 画面预览 + 状态条 -->
    <view class="card pv">
      <image class="img" :src="previewUrl" mode="aspectFill" @tap="toggleBright"/>
      <view class="mask" v-if="!fullBright"></view>
      <view class="stat">
        <view class="dot" :class="online ? 'on' : 'off'"></view>
        <text class="stat-txt">{{ statusText }}</text>
      </view>
    </view>

    <!-- 灯光模式 -->
    <view class="card">
      <view class="cap">灯光模式</view>
      <view class="seg">
        <view v-for="m in modes" :key="m.k" class="seg-i" :class="{ on: mode === m.k }" @tap="setMode(m.k)">{{ m.t }}</view>
      </view>
    </view>

    <!-- 亮度 / 平滑 -->
    <view class="card">
      <view class="cap">白光亮度 <text class="cap-v">{{ wBright }}</text></view>
      <slider :value="wBright" :min="0" :max="255" :show-value="false" activeColor="#D9A05B" backgroundColor="#2A3038" block-color="#E8ECEF" block-size="22" @change="onWBright"/>
      <view class="cap">吸色平滑 <text class="cap-v">{{ damping.toFixed(2) }}</text></view>
      <slider :value="damping" :min="0.02" :max="0.30" :step="0.01" :show-value="false" activeColor="#6B9E78" backgroundColor="#2A3038" block-color="#E8ECEF" block-size="22" @change="onDamping"/>
    </view>

    <!-- 白光作息 -->
    <view class="card">
      <view class="cap">白光作息</view>
      <view class="row">
        <picker mode="time" :value="white.start" @change="onStart">
          <view class="fld"><text class="lbl">开灯</text><text class="val">{{ white.start }}</text></view>
        </picker>
        <picker mode="time" :value="white.end" @change="onEnd">
          <view class="fld"><text class="lbl">关灯</text><text class="val">{{ white.end }}</text></view>
        </picker>
      </view>
      <view class="row">
        <view class="fld tap" @tap="stepFade('in', -5)">
          <text class="lbl">缓亮</text><text class="val">{{ white.fade_in_min }} 分</text>
          <text class="tip">左右点击加减</text>
        </view>
        <view class="fld tap" @tap="stepFade('out', 5)">
          <text class="lbl">缓暗</text><text class="val">{{ white.fade_out_min }} 分</text>
          <text class="tip">左右点击加减</text>
        </view>
      </view>
    </view>

    <!-- 息屏 -->
    <view class="foot">
      <view class="big" :class="{ off: muted }" @tap="toggleMute">{{ muted ? '恢复灯光与画面' : '一键息屏' }}</view>
    </view>
  </view>
</template>

<script>
import api from '../../common/api.js'

export default {
  data() {
    return {
      modes: [
        { k: 'ambient', t: '画面吸色' },
        { k: 'white', t: '白光主灯' },
        { k: 'off', t: '关闭' }
      ],
      mode: 'ambient',
      wBright: 255,
      damping: 0.12,
      white: { start: '07:00', end: '22:00', fade_in_min: 15, fade_out_min: 15 },
      zones: [],
      online: false,
      muted: false,
      fw: '',
      weatherText: '',
      previewUrl: '',
      fullBright: false,
      timer: null,
      statusBarH: 0
    }
  },
  onLoad() {
    try {
      const info = uni.getSystemInfoSync()
      this.statusBarH = info.statusBarHeight || 0
    } catch (e) {}
    this.boot()
  },
  onUnload() {
    if (this.timer) clearInterval(this.timer)
  },
  methods: {
    boot() {
      api.detect().then(() => {
        api.refreshLanIp()
        this.loadConfig()
        this.poll()
        this.timer = setInterval(() => { this.poll() }, 1000)
      })
    },
    loadConfig() {
      api.call('/api/config').then((r) => {
        const cfg = (r && r.config) || {}
        const lp = cfg.lamps || {}
        if (lp.white_brightness != null) this.wBright = lp.white_brightness
        if (lp.damping != null) this.damping = lp.damping
        const w = lp.white || {}
        this.white = {
          start: w.start || this.white.start,
          end: w.end || this.white.end,
          fade_in_min: w.fade_in_min != null ? w.fade_in_min : this.white.fade_in_min,
          fade_out_min: w.fade_out_min != null ? w.fade_out_min : this.white.fade_out_min
        }
        const roles = lp.roles || []
        this.zones = []
        for (let i = 0; i < 6; i++) {
          const r0 = roles[i] || { type: 'off' }
          this.zones.push(r0.zone || ('strip' + i))
        }
        const types = roles.map((r0) => (r0 && r0.type) || 'off')
        if (types.every((t) => t === 'white')) this.mode = 'white'
        else if (types.every((t) => t === 'off')) this.mode = 'off'
        else this.mode = 'ambient'
      }).catch(() => {})
    },
    poll() {
      api.call('/api/state').then((s) => {
        const dl = (s && s.device_list) || []
        this.online = !!(s && s.devices)
        this.fw = dl.length && dl[0].fw ? dl[0].fw : ''
        this.muted = !!(s && s.muted)
        const w = (s && s.weather) || {}
        const bits = []
        if (w.category_cn) bits.push(w.category_cn + (w.temp != null ? ' ' + w.temp + '°C' : ''))
        if (w.period_cn) bits.push(w.period_cn)
        if (s && s.play_name) bits.push(s.play_name)
        this.weatherText = bits.join(' · ')
        this.previewUrl = api.base() + '/api/preview.jpg?t=' + Date.now()
      }).catch(() => {})
    },
    toggleBright() {
      this.fullBright = !this.fullBright
    },
    setMode(k) {
      if (this.mode === k) return
      const roles = []
      for (let i = 0; i < 6; i++) {
        if (k === 'ambient') roles.push({ type: 'ambient', zone: this.zones[i] || ('strip' + i) })
        else if (k === 'white') roles.push({ type: 'white' })
        else roles.push({ type: 'off' })
      }
      this.mode = k
      api.call('/api/config', { method: 'PUT', data: { lamps: { roles: roles } } }).catch(() => {})
    },
    onWBright(e) {
      const v = e.detail.value
      this.wBright = v
      api.call('/api/config', { method: 'PUT', data: { lamps: { white_brightness: v } } }).catch(() => {})
    },
    onDamping(e) {
      const v = e.detail.value
      this.damping = v
      api.call('/api/config', { method: 'PUT', data: { lamps: { damping: v } } }).catch(() => {})
    },
    onStart(e) {
      this.white.start = e.detail.value
      this.saveWhite({ start: e.detail.value })
    },
    onEnd(e) {
      this.white.end = e.detail.value
      this.saveWhite({ end: e.detail.value })
    },
    stepFade(which, delta) {
      const key = which === 'in' ? 'fade_in_min' : 'fade_out_min'
      let v = Number(this.white[key] || 0) + delta
      if (v < 0) v = 0
      if (v > 120) v = 120
      const patch = {}
      patch[key] = v
      this.$set(this.white, key, v)
      this.saveWhite(patch)
    },
    saveWhite(patch) {
      api.call('/api/config', { method: 'PUT', data: { lamps: { white: patch } } }).catch(() => {})
    },
    toggleMute() {
      const next = !this.muted
      api.call('/api/runtime', { method: 'POST', data: { muted: next } }).then(() => {
        this.muted = next
      }).catch(() => {})
    }
  },
  computed: {
    statusText() {
      const bits = []
      bits.push(this.online ? '设备在线' : '设备离线')
      if (this.fw) bits.push('固件 ' + this.fw)
      if (this.weatherText) bits.push(this.weatherText)
      return bits.join(' · ')
    }
  }
}
</script>

<style scoped>
.page { padding: 0 16px calc(40px + env(safe-area-inset-bottom)); }
.hd { padding: 26px 2px 14px; }
.ttl { font-size: 22px; font-weight: 600; letter-spacing: 1px; }
.sub { font-size: 11px; color: #8A94A0; margin-top: 3px; }
.card { background: #181C20; border: 1px solid #2A3038; border-radius: 12px; padding: 14px; margin-bottom: 12px; }
.cap { font-size: 12px; color: #8A94A0; margin-bottom: 6px; }
.cap-v { color: #E8ECEF; float: right; }
.pv { padding: 0; overflow: hidden; position: relative; }
.img { width: 100%; height: 380rpx; display: block; background: #0F1115; }
.mask { position: absolute; left: 0; right: 0; top: 0; bottom: 46rpx; background: rgba(15,17,21,0.35); }
.stat { display: flex; align-items: center; padding: 12rpx 14rpx; }
.dot { width: 16rpx; height: 16rpx; border-radius: 50%; margin-right: 10rpx; }
.dot.on { background: #6B9E78; box-shadow: 0 0 10rpx #6B9E78; }
.dot.off { background: #555; }
.stat-txt { font-size: 12px; color: #8A94A0; }
.seg { display: flex; }
.seg-i { flex: 1; text-align: center; padding: 20rpx 0; font-size: 15px; color: #8A94A0; background: #101418; border: 1px solid #2A3038; border-radius: 10rpx; margin-right: 10rpx; }
.seg-i:last-child { margin-right: 0; }
.seg-i.on { color: #0F1115; background: #6B9E78; border-color: #6B9E78; font-weight: 600; }
.row { display: flex; }
.fld { flex: 1; background: #101418; border: 1px solid #2A3038; border-radius: 10rpx; padding: 14rpx 16rpx; margin-right: 10rpx; }
.fld:last-child { margin-right: 0; }
.lbl { font-size: 11px; color: #8A94A0; }
.val { display: block; font-size: 19px; margin-top: 4px; }
.tip { display: block; font-size: 10px; color: #6b7480; margin-top: 4px; }
.foot { margin-top: 6px; }
.big { text-align: center; padding: 30rpx 0; border-radius: 14px; background: #222a24; border: 1px solid #6B9E78; color: #E8ECEF; font-size: 16px; }
.big.off { background: #3a2a24; border-color: #D9A05B; color: #D9A05B; }
</style>
