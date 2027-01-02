import { reactive } from 'vue'

const SETTINGS_KEY = 'owllab_settings_v1'

export function createDefaultSettings() {
  return {
    deepseekApiKey: '',
    deepseekBaseUrl: 'https://api.deepseek.com',
    deepseekModel: 'deepseek-chat',

    aiDefaultPersona: 'warm',
    patrolIntervalSec: 10,
    allowAiAutoSchedule: true,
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

function loadSettings() {
  const base = createDefaultSettings()
  if (typeof localStorage === 'undefined') return base
  try {
    const raw = localStorage.getItem(SETTINGS_KEY)
    if (raw) {
      return { ...base, ...JSON.parse(raw) }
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

let nextNotifId = 4

export const workbenchStore = reactive({
  theme: 'light',
  backendOnline: false,
  toastMsg: '',
  toastVisible: false,
  emergencyStopSeq: 0,
  _toastTimer: null,

  mascotState: 'idle',
  mascotCaption: '待机巡检中',
  _mascotTimer: null,

  settings: loadSettings(),

  notifications: [
    {
      id: 1,
      level: 'warn',
      module: '环境',
      time: '16:12:08',
      title: 'CUSUM 升温漂移告警',
      detail: '光照度跃升至 820 lx 后，温度连续 12s 呈正向漂移（已触发一次 S⁺ 越限提醒）。',
      read: false,
    },
    {
      id: 2,
      level: 'info',
      module: 'ADS',
      time: '16:14:22',
      title: 'ReconTask 栈水位巡检记录',
      detail: '当前栈高水位 69%（低于 75% 安全告警线），EDF-VD 调度保持 Miss=0。',
      read: false,
    },
    {
      id: 3,
      level: 'warn',
      module: '环境',
      time: '16:18:45',
      title: 'DHT11 信号短暂中断 7s',
      detail: '采样序列已按缺测断线处理，未做补零插值；当前已恢复正常读数。',
      read: true,
    },
  ],

  saveSettings() {
    if (typeof localStorage !== 'undefined') {
      try {
        localStorage.setItem(SETTINGS_KEY, JSON.stringify(this.settings))
      } catch {
        // ignore storage errors
      }
    }
    this.showToast('系统设置已保存')
  },

  resetSettings() {
    Object.assign(this.settings, createDefaultSettings())
    this.saveSettings()
    this.showToast('已恢复默认设置')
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
    this.mascotState = next
    const defaultCaptions = {
      idle: '待机巡检中',
      thinking: '思考分析中…',
      scanning: '红外扫描中…',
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

  triggerEmergencyStop() {
    this.emergencyStopSeq += 1
    this.setMascotState('alert', 'STOP 急停触发', 5000)
    this.addNotification({
      level: 'critical',
      module: '急停',
      title: '全局 STOP 急停已触发',
      detail: '已撤去云台舵机 PWM 并通知 StopGuard 抢占低优先级线程（独立供电激光请使用物理开关关闭）。',
    })
    this.showToast('STOP 急停已触发：扫描已中止并通知调度抢占')
  },
})
