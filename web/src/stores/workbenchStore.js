import { reactive } from 'vue'
import { createTelemetryStream, fetchJson, initSession } from '../api/telemetryClient.js'

const SETTINGS_KEY = 'owllab_settings_v1'
const MEMORIES_KEY = 'owllab_memories_v1'

export function createDefaultSettings() {
  return {
    deepseekModel: 'deepseek-chat',

    aiDefaultPersona: 'warm',
    patrolIntervalSec: 10,
    allowAiAutoSchedule: false,
    requireHumanGate: true,

    tempWarnC: 29.0,
    rhHighPct: 70,
    rhLowPct: 35,
    defaultRtsSmooth: true,

    stackWarnPct: 75,
    cpuWarnPct: 82,
    baudRate: 115200,
    backendUrl: 'http://127.0.0.1:8000',
  }
}

export function sanitizeSettings(rawObj) {
  const base = createDefaultSettings()
  if (!rawObj || typeof rawObj !== 'object') return { settings: base, hadLegacySecret: false }
  const hadLegacySecret = 'deepseekApiKey' in rawObj || 'deepseekBaseUrl' in rawObj
  const next = { ...base }
  for (const key of Object.keys(base)) {
    if (key in rawObj && rawObj[key] !== undefined) {
      next[key] = rawObj[key]
    }
  }
  next.requireHumanGate = true
  return { settings: next, hadLegacySecret }
}

function loadSettings() {
  const base = createDefaultSettings()
  if (typeof localStorage === 'undefined') return base
  try {
    const raw = localStorage.getItem(SETTINGS_KEY)
    if (raw) {
      const { settings, hadLegacySecret } = sanitizeSettings(JSON.parse(raw))
      if (hadLegacySecret) {
        localStorage.setItem(SETTINGS_KEY, JSON.stringify(settings))
      }
      return settings
    }
  } catch {
    // ignore storage errors
  }
  return base
}

function nowClock() {
  const d = new Date()
  return `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}:${String(d.getSeconds()).padStart(2, '0')}`
}

let nextNotifId = 1

export const workbenchStore = reactive({
  theme: 'light',
  backendOnline: false,
  mqttConnected: false,
  hi3861Online: null,
  esp32Online: null,
  lastProbeAt: '',
  streamStatus: 'idle',
  liveEnvEvents: [],
  liveOsEvents: [],
  livePointEvents: [],
  liveEnvSeq: 0,
  liveOsSeq: 0,
  livePointSeq: 0,
  liveEventCount: 0,
  lastEventId: 0,
  bootFirstSeen: new Map(),
  realScanPhase: 'IDLE',
  _scanLifecycle: null,
  lastLiveEventAt: '',
  lastEnvEventMs: 0,
  lastOsEventMs: 0,
  _telemetryStream: null,
  _streamGen: 0,
  _streamStarting: false,
  toastMsg: '',
  toastVisible: false,
  emergencyStopSeq: 0,
  memoryClearSeq: 0,
  _toastTimer: null,

  mascotState: 'idle',
  mascotCaption: '待机（SIM）',
  _mascotTimer: null,

  settings: loadSettings(),

  notifications: [],

  saveSettings() {
    this.settings.requireHumanGate = true
    if (typeof localStorage !== 'undefined') {
      try {
        const { settings } = sanitizeSettings(this.settings)
        localStorage.setItem(SETTINGS_KEY, JSON.stringify(settings))
      } catch {
        // ignore storage errors
      }
    }
    this.showToast('系统设置已保存（安全门禁强制开启）')
  },

  resetSettings() {
    Object.assign(this.settings, createDefaultSettings())
    this.saveSettings()
    this.showToast('已恢复默认设置')
  },

  clearOwlMemories() {
    if (typeof localStorage !== 'undefined') {
      try {
        localStorage.setItem(MEMORIES_KEY, '[]')
      } catch {
        // ignore storage errors
      }
    }
    this.memoryClearSeq += 1
    this.showToast('已清空 OwlBot 长期记忆')
  },

  addNotification({ level = 'info', module = '系统', title, detail }) {
    this.notifications.unshift({
      id: nextNotifId++,
      level,
      module,
      time: nowClock(),
      title,
      detail,
      read: false,
    })
    if (this.notifications.length > 50) {
      this.notifications.length = 50
    }
  },

  markAllRead() {
    this.notifications.forEach((n) => {
      n.read = true
    })
  },

  clearNotifications() {
    this.notifications.splice(0, this.notifications.length)
  },

  toggleTheme() {
    this.theme = this.theme === 'dark' ? 'light' : 'dark'
    if (typeof document !== 'undefined') {
      document.documentElement.setAttribute('data-theme', this.theme)
    }
    this.showToast(this.theme === 'dark' ? '已切换至深色主题' : '已切换至浅色主题')
  },

  setTheme(mode) {
    this.theme = mode === 'dark' ? 'dark' : 'light'
    if (typeof document !== 'undefined') {
      document.documentElement.setAttribute('data-theme', this.theme)
    }
  },

  showToast(msg, durationMs = 2600) {
    this.toastMsg = msg
    this.toastVisible = true
    if (this._toastTimer) {
      clearTimeout(this._toastTimer)
    }
    this._toastTimer = setTimeout(() => {
      this.toastVisible = false
      this._toastTimer = null
    }, durationMs)
  },

  setMascotState(state, caption = '', revertMs = 0) {
    const allowed = ['idle', 'thinking', 'scanning', 'alert', 'success']
    const next = allowed.includes(state) ? state : 'idle'
    // Keep active alert higher priority than transient success/thinking states
    if (this.mascotState === 'alert' && (next === 'success' || next === 'thinking')) {
      return
    }
    this.mascotState = next
    const defaultCaptions = {
      idle: '待机（SIM）',
      thinking: '思考分析中…',
      scanning: '红外扫描中（SIM）',
      alert: '异常告警！',
      success: '任务已完成',
    }
    this.mascotCaption = caption || defaultCaptions[next]
    if (this._mascotTimer) {
      clearTimeout(this._mascotTimer)
      this._mascotTimer = null
    }
    if (revertMs > 0 && next !== 'idle') {
      this._mascotTimer = setTimeout(() => {
        this.mascotState = 'idle'
        this.mascotCaption = defaultCaptions.idle
        this._mascotTimer = null
      }, revertMs)
    }
  },

  applyDevicesSnapshot(items) {
    if (!Array.isArray(items)) {
      this.hi3861Online = null
      this.esp32Online = null
      return
    }
    const labelOf = (x) => String(x?.device_id ?? x?.device ?? x?.name ?? '')
    const hi = items.find((x) => /hi3861|bearpi/i.test(labelOf(x)))
    const esp = items.find((x) => /esp32|gimbal|display/i.test(labelOf(x)))
    this.hi3861Online = hi ? Boolean(hi.online) : false
    this.esp32Online = esp ? Boolean(esp.online) : false
  },

  ingestTelemetryEvent(ev) {
    if (!ev || typeof ev !== 'object') return
    const evId = Number(ev.event_id ?? ev.id ?? 0)
    if (Number.isFinite(evId) && evId > 0) {
      if (evId <= this.lastEventId) return
      this.lastEventId = evId
    }
    const type = ev.message_type || ev.type || ''
    const nowMs = Date.now()
    if (type === 'env') {
      const p = ev.payload || ev
      const d = p.device ?? ev.device ?? ''
      const b = p.boot_id ?? ev.boot_id ?? ''
      const key = `${d}\u0000${b}`
      if (!this.bootFirstSeen.has(key)) {
        const order = Number.isFinite(evId) && evId > 0 ? evId : this.liveEnvSeq + 1
        this.bootFirstSeen.set(key, {
          device: p.device ?? ev.device ?? null,
          bootId: p.boot_id ?? ev.boot_id ?? null,
          firstOrder: order,
        })
      }
      this.liveEnvEvents.push(ev)
      if (this.liveEnvEvents.length > 240) this.liveEnvEvents.shift()
      this.liveEnvSeq += 1
      this.lastEnvEventMs = nowMs
    } else if (type === 'os') {
      this.liveOsEvents.push(ev)
      if (this.liveOsEvents.length > 120) this.liveOsEvents.shift()
      this.liveOsSeq += 1
      this.lastOsEventMs = nowMs
    } else if (type === 'point') {
      this.livePointEvents.push(ev)
      if (this.livePointEvents.length > 200) this.livePointEvents.shift()
      this.livePointSeq += 1
    }
    this.liveEventCount += 1
    this.lastLiveEventAt = nowClock()
  },

  async startLiveTelemetry(opts = {}) {
    if (this._telemetryStream || this._streamStarting) return
    const gen = ++this._streamGen
    this._streamStarting = true
    try {
      await initSession({ timeoutMs: 2000 })
    } catch {
      // Session cookie may already be set via HTML response or backend unavailable
    }
    if (gen !== this._streamGen || !this._streamStarting) {
      return
    }
    const stream = createTelemetryStream({
      initialCursor: this.lastEventId,
      onEvent: (ev) => this.ingestTelemetryEvent(ev),
      onStatus: (status) => { this.streamStatus = status },
      ...opts,
    })
    this._telemetryStream = stream
    this._streamStarting = false
    stream.start()
  },

  stopLiveTelemetry() {
    this._streamGen += 1
    this._streamStarting = false
    if (this._telemetryStream) {
      this._telemetryStream.stop()
      this._telemetryStream = null
    }
    this.streamStatus = 'idle'
  },

  async triggerEmergencyStop(fetchOpts = {}) {
    this.emergencyStopSeq += 1
    this.setMascotState('alert', 'STOP 急停触发', 5000)

    if (!this.backendOnline) {
      this.addNotification({
        level: 'warn',
        module: '急停',
        title: '本地演示 STOP 已触发（未连接硬件）',
        detail: '当前处于离线 SIM 演示模式，未向云台或板端发送真实急停指令，仅停止本地模拟动画。',
      })
      this.showToast('演示模式：已停止本地模拟（未发送真实硬件急停）')
      return { ok: false, deviceConfirmed: false }
    }

    try {
      const resp = await fetchJson('/api/v1/gimbal/stop', {
        method: 'POST',
        timeoutMs: 2500,
        ...fetchOpts,
      })
      const deviceConfirmed = resp?.device_confirmed === true
      if (deviceConfirmed) {
        this.addNotification({
          level: 'critical',
          module: '急停',
          title: '全局 STOP 急停已确认',
          detail: '后端已接收 /api/v1/gimbal/stop 且设备已确认停机（独立供电激光请使用物理开关关闭）。',
        })
        this.showToast('STOP 急停已下发并获设备确认')
      } else {
        this.addNotification({
          level: 'warn',
          module: '急停',
          title: '后端已收到 STOP，但设备未确认',
          detail: '后端已接收 /api/v1/gimbal/stop，但返回 device_confirmed=false，请使用独立物理开关确认停机。',
        })
        this.showToast('后端已收到 STOP（设备未确认，请物理核验）')
      }
      return { ok: true, deviceConfirmed }
    } catch {
      this.addNotification({
        level: 'warn',
        module: '急停',
        title: 'STOP 急停未送达硬件（仅停止本地模拟）',
        detail: '向 /api/v1/gimbal/stop 发送急停请求失败，请检查串口/后端连接并使用物理开关断开危险负载。',
      })
      this.showToast('急停请求失败：仅已停止本地模拟动画')
      return { ok: false, deviceConfirmed: false }
    }
  },
})
