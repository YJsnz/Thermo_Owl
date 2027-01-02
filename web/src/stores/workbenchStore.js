import { reactive } from 'vue'

export const workbenchStore = reactive({
  theme: 'light',
  backendOnline: false,
  toastMsg: '',
  toastVisible: false,
  emergencyStopSeq: 0,
  _toastTimer: null,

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

  triggerEmergencyStop() {
    this.emergencyStopSeq += 1
    this.showToast('STOP 急停已触发：扫描已中止并通知调度抢占')
  },
})
