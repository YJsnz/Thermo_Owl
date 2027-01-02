<template>
  <!-- Notification Center Slide-Over -->
  <Transition name="drawer-fade">
    <div v-if="notifOpen" class="overlay-mask" @click.self="$emit('update:notifOpen', false)">
      <aside class="hig-card notif-drawer" role="dialog" aria-label="异常通知中心">
        <div class="dr-head">
          <div class="dr-title-wrap">
            <h2 class="dr-title">异常通知中心</h2>
            <span v-if="unreadCount > 0" class="unread-pill">{{ unreadCount }} 未读</span>
          </div>
          <div class="dr-actions">
            <button type="button" class="link-btn" @click="workbenchStore.markAllRead()">全部已读</button>
            <button type="button" class="link-btn" @click="workbenchStore.clearNotifications()">清空</button>
            <button type="button" class="close-btn" aria-label="关闭通知" @click="$emit('update:notifOpen', false)">×</button>
          </div>
        </div>

        <div class="filter-pills">
          <button
            v-for="f in filters"
            :key="f.id"
            type="button"
            class="fp-btn"
            :class="{ 'is-active': notifFilter === f.id }"
            @click="notifFilter = f.id"
          >
            {{ f.label }}
          </button>
        </div>

        <div class="notif-list">
          <div
            v-for="n in filteredNotifications"
            :key="n.id"
            class="notif-card"
            :class="[`lv-${n.level}`, { 'is-unread': !n.read }]"
            @click="n.read = true"
          >
            <div class="nc-head">
              <span class="nc-mod">{{ n.module }}</span>
              <span class="nc-time">{{ n.time }}</span>
            </div>
            <strong class="nc-title">{{ n.title }}</strong>
            <p class="nc-detail">{{ n.detail }}</p>
          </div>
          <div v-if="filteredNotifications.length === 0" class="empty-state">
            当前暂无告警记录（离线演示模式下不代表真实硬件状态）。
          </div>
        </div>
      </aside>
    </div>
  </Transition>

  <!-- macOS-style System Settings Modal -->
  <Transition name="drawer-fade">
    <div v-if="settingsOpen" class="overlay-mask overlay-mask--center" @click.self="$emit('update:settingsOpen', false)">
      <div class="hig-card settings-modal" role="dialog" aria-label="系统设置">
        <aside class="st-nav">
          <div class="st-brand">系统设置</div>
          <button
            v-for="t in settingsTabs"
            :key="t.id"
            type="button"
            class="st-tab"
            :class="{ 'is-active': activeTab === t.id }"
            @click="activeTab = t.id"
          >
            {{ t.label }}
          </button>
        </aside>

        <div class="st-body">
          <div class="st-head">
            <h2 class="dr-title">{{ currentTabLabel }}</h2>
            <button type="button" class="close-btn" aria-label="关闭设置" @click="$emit('update:settingsOpen', false)">×</button>
          </div>

          <div class="st-content">
            <!-- Tab 1: DeepSeek API -->
            <div v-if="activeTab === 'deepseek'" class="st-pane">
              <div class="st-group">
                <div class="security-note">
                  <strong>安全模式：密钥仅发送到本机 FastAPI 进程内存</strong>
                  <p>
                    浏览器不会将 API Key 写入 <code>localStorage</code>，保存后输入框立即清空；代理地址固定为 <code>https://api.deepseek.com</code>。
                  </p>
                </div>

                <div v-if="assistantCfg" class="test-banner" :class="assistantCfg.configured ? 'is-ok' : 'is-err'">
                  {{ assistantCfg.configured ? `后端已配置密钥 ${assistantCfg.masked_key}（来源：${assistantCfg.source}）` : '后端暂未配置 DeepSeek API Key（当前使用本地规则回退）' }}
                </div>

                <label class="st-field">
                  <span>填写 DeepSeek API Key（仅提交到本机后端）</span>
                  <div class="key-row">
                    <input
                      v-model="deepseekKeyInput"
                      type="password"
                      class="st-input"
                      placeholder="sk-xxxxxxxxxxxxxxxxxxxxxxxx"
                      autocomplete="off"
                    />
                  </div>
                </label>

                <label class="st-field">
                  <span>模型选择</span>
                  <select v-model="workbenchStore.settings.deepseekModel" class="st-input">
                    <option value="deepseek-chat">deepseek-chat（通用对话 / 快速响应）</option>
                    <option value="deepseek-reasoner">deepseek-reasoner（深度推理 / 联合会诊）</option>
                  </select>
                </label>
              </div>

              <div class="st-btn-row">
                <button type="button" class="hig-btn hig-btn--primary" :disabled="savingKey" @click="saveDeepSeekKey">
                  {{ savingKey ? '保存中…' : '保存到本机后端' }}
                </button>
                <button type="button" class="hig-btn" :disabled="testingApi" @click="testDeepSeek">
                  {{ testingApi ? '测试中…' : '测试 DeepSeek 连通' }}
                </button>
                <button v-if="assistantCfg?.configured" type="button" class="hig-btn hig-btn--danger" @click="clearDeepSeekKey">
                  清除密钥
                </button>
              </div>

              <div v-if="apiTestResult" class="test-banner" :class="apiTestResult.ok ? 'is-ok' : 'is-err'">
                {{ apiTestResult.text }}
              </div>
              <p class="st-hint">
                说明：如需重启后自动生效，也可在未提交的 <code>server/.env.local</code> 中设置 <code>DEEPSEEK_API_KEY</code>。
              </p>
            </div>

            <!-- Tab 2: AI & Steward -->
            <div v-else-if="activeTab === 'ai'" class="st-pane">
              <div class="st-group">
                <label class="st-field">
                  <span>默认人格风格</span>
                  <select v-model="workbenchStore.settings.aiDefaultPersona" class="st-input">
                    <option value="warm">温暖伙伴（Dot 风格）</option>
                    <option value="witty">毒舌极客（Grok 风格）</option>
                    <option value="precision">严谨科研（Gemini 风格）</option>
                  </select>
                </label>

                <label class="st-field">
                  <span>总管静默巡检周期</span>
                  <select v-model.number="workbenchStore.settings.patrolIntervalSec" class="st-input">
                    <option :value="10">每 10 秒</option>
                    <option :value="30">每 30 秒</option>
                    <option :value="60">每 60 秒</option>
                  </select>
                </label>

                <label class="st-switch-row">
                  <span>允许 AI 预演主动调度（仅 SIM 演示）</span>
                  <span class="ios-switch">
                    <input v-model="workbenchStore.settings.allowAiAutoSchedule" type="checkbox" />
                    <span class="ios-switch-track"></span>
                  </span>
                </label>

                <label class="st-switch-row">
                  <span>硬件动作人工确认门禁（强制开启，不可关闭）</span>
                  <span class="ios-switch">
                    <input :checked="true" disabled type="checkbox" />
                    <span class="ios-switch-track"></span>
                  </span>
                </label>
              </div>

              <div class="st-btn-row">
                <button type="button" class="hig-btn hig-btn--primary" @click="workbenchStore.saveSettings()">保存设置</button>
                <button type="button" class="hig-btn" @click="clearOwlMemories">清空 OwlBot 记忆</button>
              </div>
            </div>

            <!-- Tab 3: Environment & Alerts -->
            <div v-else-if="activeTab === 'env'" class="st-pane">
              <div class="st-group">
                <label class="st-field">
                  <span>高温预警阈值 (°C)</span>
                  <input v-model.number="workbenchStore.settings.tempWarnC" type="number" step="0.5" class="st-input" />
                </label>
                <label class="st-field">
                  <span>高湿预警阈值 (RH %)</span>
                  <input v-model.number="workbenchStore.settings.rhHighPct" type="number" step="1" class="st-input" />
                </label>
                <label class="st-field">
                  <span>低湿预警阈值 (RH %)</span>
                  <input v-model.number="workbenchStore.settings.rhLowPct" type="number" step="1" class="st-input" />
                </label>
                <label class="st-switch-row">
                  <span>默认启用 RTS 双向卡尔曼平滑</span>
                  <span class="ios-switch">
                    <input v-model="workbenchStore.settings.defaultRtsSmooth" type="checkbox" />
                    <span class="ios-switch-track"></span>
                  </span>
                </label>
              </div>
              <button type="button" class="hig-btn hig-btn--primary" @click="workbenchStore.saveSettings()">保存阈值</button>
            </div>

            <!-- Tab 4: Kernel & Hardware -->
            <div v-else-if="activeTab === 'hw'" class="st-pane">
              <div class="st-group">
                <label class="st-field">
                  <span>栈水位告警线 (%)</span>
                  <input v-model.number="workbenchStore.settings.stackWarnPct" type="number" min="50" max="95" class="st-input" />
                </label>
                <label class="st-field">
                  <span>CPU 利用率告警线 (%)</span>
                  <input v-model.number="workbenchStore.settings.cpuWarnPct" type="number" min="50" max="98" class="st-input" />
                </label>
                <label class="st-field">
                  <span>串口波特率（预演配置，后端接入后生效）</span>
                  <select v-model.number="workbenchStore.settings.baudRate" class="st-input">
                    <option :value="115200">115200 8N1</option>
                    <option :value="921600">921600 8N1</option>
                  </select>
                </label>
                <label class="st-field">
                  <span>FastAPI 后端地址（预演配置，当前使用同源 /api 代理）</span>
                  <input v-model="workbenchStore.settings.backendUrl" type="text" class="st-input" />
                </label>
              </div>
              <div class="st-btn-row">
                <button type="button" class="hig-btn hig-btn--primary" @click="testBackend">测试后端健康</button>
                <button type="button" class="hig-btn" @click="workbenchStore.saveSettings()">保存配置</button>
              </div>
              <div v-if="backendTestText" class="test-banner" :class="workbenchStore.backendOnline ? 'is-ok' : 'is-err'">
                {{ backendTestText }}
              </div>
            </div>

            <!-- Tab 5: Appearance & Reset -->
            <div v-else class="st-pane">
              <div class="st-group">
                <label class="st-switch-row">
                  <span>深色模式 (Dark Mode)</span>
                  <span class="ios-switch">
                    <input :checked="workbenchStore.theme === 'dark'" type="checkbox" @change="workbenchStore.toggleTheme()" />
                    <span class="ios-switch-track"></span>
                  </span>
                </label>
              </div>
              <button type="button" class="hig-btn hig-btn--danger" @click="workbenchStore.resetSettings()">
                恢复全部默认设置
              </button>
            </div>
          </div>
        </div>
      </div>
    </div>
  </Transition>
</template>

<script setup>
import { computed, ref, watch } from 'vue'
import {
  fetchAssistantConfig,
  fetchHealth,
  saveAssistantConfig,
  testAssistantConfig,
} from '../api/telemetryClient.js'
import { workbenchStore } from '../stores/workbenchStore.js'

const props = defineProps({
  notifOpen: { type: Boolean, default: false },
  settingsOpen: { type: Boolean, default: false },
})
defineEmits(['update:notifOpen', 'update:settingsOpen'])

const filters = [
  { id: 'all', label: '全部' },
  { id: 'critical', label: '严重' },
  { id: 'warn', label: '警告' },
]
const notifFilter = ref('all')

const settingsTabs = [
  { id: 'deepseek', label: 'DeepSeek API' },
  { id: 'ai', label: 'AI 与总管' },
  { id: 'env', label: '环境与告警' },
  { id: 'hw', label: '内核与硬件' },
  { id: 'theme', label: '外观与重置' },
]
const activeTab = ref('deepseek')
const deepseekKeyInput = ref('')
const savingKey = ref(false)
const testingApi = ref(false)
const assistantCfg = ref(null)
const apiTestResult = ref(null)
const backendTestText = ref('')

async function loadAssistantStatus() {
  try {
    assistantCfg.value = await fetchAssistantConfig({ timeoutMs: 2500 })
  } catch {
    assistantCfg.value = null
  }
}

watch(
  () => props.settingsOpen,
  (open) => {
    if (open) {
      loadAssistantStatus()
    } else {
      deepseekKeyInput.value = ''
    }
  },
)

const currentTabLabel = computed(
  () => settingsTabs.find((t) => t.id === activeTab.value)?.label || '系统设置',
)

const unreadCount = computed(
  () => workbenchStore.notifications.filter((n) => !n.read).length,
)

const filteredNotifications = computed(() => {
  if (notifFilter.value === 'all') return workbenchStore.notifications
  return workbenchStore.notifications.filter((n) => n.level === notifFilter.value)
})

async function saveDeepSeekKey() {
  const key = deepseekKeyInput.value.trim()
  savingKey.value = true
  apiTestResult.value = null
  try {
    const payload = { model: workbenchStore.settings.deepseekModel }
    if (key) payload.api_key = key
    assistantCfg.value = await saveAssistantConfig(payload)
    deepseekKeyInput.value = ''
    workbenchStore.saveSettings()
    apiTestResult.value = { ok: true, text: '已安全保存到本机 FastAPI 进程内存（浏览器未落盘）✓' }
  } catch (err) {
    deepseekKeyInput.value = ''
    apiTestResult.value = { ok: false, text: `保存失败：${err?.message || '请确认后端已启动并刷新页面获取会话令牌'}` }
  } finally {
    savingKey.value = false
  }
}

async function clearDeepSeekKey() {
  try {
    assistantCfg.value = await saveAssistantConfig({ clear: true })
    apiTestResult.value = { ok: true, text: '已清除本机后端内存中的 DeepSeek API Key。' }
  } catch (err) {
    apiTestResult.value = { ok: false, text: `清除失败：${err?.message || 'Unknown error'}` }
  }
}

async function testDeepSeek() {
  testingApi.value = true
  apiTestResult.value = null
  try {
    const res = await testAssistantConfig()
    apiTestResult.value = { ok: Boolean(res?.ok), text: res?.detail || (res?.ok ? '连通成功 ✓' : '连通失败') }
  } catch (err) {
    apiTestResult.value = { ok: false, text: `测试失败：${err?.message || 'Unknown error'}` }
  } finally {
    testingApi.value = false
  }
}

async function testBackend() {
  backendTestText.value = '正在检测同源 /api/v1/health…'
  try {
    const h = await fetchHealth({ timeoutMs: 2500 })
    const ok = Boolean(h?.ok)
    const mqtt = Boolean(ok && h?.mqtt_connected)
    workbenchStore.backendOnline = ok
    workbenchStore.mqttConnected = mqtt
    backendTestText.value = ok
      ? `FastAPI 后端在线 ✓（MQTT=${mqtt ? '已连接' : '未连接'}）`
      : 'FastAPI 返回异常状态（ok≠true）'
  } catch {
    workbenchStore.backendOnline = false
    workbenchStore.mqttConnected = false
    backendTestText.value = 'FastAPI 离线（当前使用本地 SIM 回退）'
  }
}

function clearOwlMemories() {
  workbenchStore.clearOwlMemories()
}
</script>

<style scoped>
.overlay-mask {
  position: fixed;
  inset: 0;
  z-index: 80;
  background: rgba(15, 23, 42, 0.36);
  backdrop-filter: blur(6px);
  display: flex;
  justify-content: flex-end;
  padding: 16px;
}

.overlay-mask--center {
  justify-content: center;
  align-items: center;
}

.notif-drawer {
  width: min(380px, 100%);
  height: 100%;
  padding: 18px;
  display: flex;
  flex-direction: column;
  gap: 12px;
}

.dr-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 8px;
}
.dr-title-wrap { display: inline-flex; align-items: center; gap: 8px; }
.dr-title { margin: 0; font-size: 1rem; font-weight: 700; }
.unread-pill {
  padding: 2px 7px;
  border-radius: 999px;
  font-size: 0.66rem;
  font-weight: 700;
  color: var(--danger);
  background: var(--danger-soft);
}
.dr-actions { display: inline-flex; align-items: center; gap: 8px; }
.link-btn { border: none; background: transparent; color: var(--ios-blue); font-size: 0.72rem; font-weight: 600; cursor: pointer; }
.close-btn {
  width: 26px; height: 26px; border-radius: 50%; border: 1px solid var(--border);
  background: var(--surface-muted); color: var(--ink); font-size: 1rem; line-height: 1; cursor: pointer;
}

.filter-pills { display: flex; gap: 6px; }
.fp-btn {
  padding: 4px 10px; border-radius: 999px; border: 1px solid var(--border);
  background: var(--surface-muted); color: var(--muted); font-size: 0.7rem; font-weight: 600; cursor: pointer;
}
.fp-btn.is-active { background: var(--accent-soft); border-color: rgba(0, 122, 255, 0.35); color: var(--ios-blue); }

.notif-list { flex: 1; overflow-y: auto; display: flex; flex-direction: column; gap: 8px; }
.notif-card {
  padding: 11px 12px; border-radius: 13px; background: var(--surface-muted);
  border: 1px solid var(--border); border-left-width: 3px; cursor: pointer;
}
.notif-card.lv-critical { border-left-color: var(--ios-red); }
.notif-card.lv-warn { border-left-color: var(--ios-orange); }
.notif-card.lv-info { border-left-color: var(--ios-blue); }
.notif-card.is-unread { background: var(--surface); box-shadow: var(--shadow-soft); }
.nc-head { display: flex; justify-content: space-between; font-size: 0.65rem; color: var(--muted); margin-bottom: 3px; }
.nc-mod { font-weight: 700; color: var(--ink-soft); }
.nc-title { display: block; font-size: 0.78rem; color: var(--ink); }
.nc-detail { margin: 3px 0 0; font-size: 0.72rem; line-height: 1.45; color: var(--muted); }
.empty-state { padding: 28px 12px; text-align: center; font-size: 0.76rem; color: var(--muted); }

/* Settings Modal */
.settings-modal {
  width: min(720px, 96vw);
  height: min(520px, 88vh);
  padding: 0;
  display: grid;
  grid-template-columns: 186px 1fr;
  overflow: hidden;
}

.st-nav {
  padding: 18px 12px;
  background: var(--surface-muted);
  border-right: 1px solid var(--border);
  display: flex;
  flex-direction: column;
  gap: 4px;
}
.st-brand { font-size: 0.88rem; font-weight: 700; padding: 0 10px 10px; color: var(--ink); }
.st-tab {
  padding: 8px 10px; border-radius: 10px; border: none; background: transparent;
  color: var(--ink-soft); font-size: 0.78rem; font-weight: 500; text-align: left; cursor: pointer;
}
.st-tab.is-active { background: var(--ios-blue); color: #ffffff; font-weight: 600; }

.st-body { display: flex; flex-direction: column; min-width: 0; overflow: hidden; }
.st-head {
  display: flex; justify-content: space-between; align-items: center;
  padding: 16px 20px; border-bottom: 1px solid var(--border);
}
.st-content { flex: 1; overflow-y: auto; padding: 18px 20px; }
.st-pane { display: flex; flex-direction: column; gap: 12px; }
.st-group { display: flex; flex-direction: column; gap: 10px; }
.st-field { display: flex; flex-direction: column; gap: 4px; font-size: 0.75rem; font-weight: 600; color: var(--ink-soft); }
.st-input {
  padding: 7px 10px; border-radius: 10px; border: 1px solid var(--border-strong);
  background: var(--surface-muted); color: var(--ink); font-size: 0.78rem; outline: none;
}
.key-row { display: flex; gap: 6px; }
.key-row .st-input { flex: 1; }
.st-mini-btn {
  padding: 0 12px; border-radius: 10px; border: 1px solid var(--border-strong);
  background: var(--surface); color: var(--ink-soft); font-size: 0.72rem; cursor: pointer;
}
.st-switch-row {
  display: flex; justify-content: space-between; align-items: center; gap: 12px;
  padding: 8px 10px; border-radius: 10px; background: var(--surface-muted); font-size: 0.76rem;
}
.st-btn-row { display: flex; gap: 8px; flex-wrap: wrap; }
.test-banner { padding: 8px 12px; border-radius: 10px; font-size: 0.74rem; font-weight: 600; }
.test-banner.is-ok { background: var(--success-soft); color: var(--success); }
.test-banner.is-err { background: var(--danger-soft); color: var(--danger); }
.st-hint { margin: 0; font-size: 0.69rem; line-height: 1.45; color: var(--muted); }
.security-note {
  padding: 10px 12px;
  border-radius: 12px;
  background: var(--accent-soft);
  border: 1px solid rgba(0, 122, 255, 0.25);
  font-size: 0.74rem;
  color: var(--ink-soft);
}
.security-note p { margin: 4px 0 0; line-height: 1.48; color: var(--muted); }

.drawer-fade-enter-active, .drawer-fade-leave-active { transition: opacity 200ms ease; }
.drawer-fade-enter-from, .drawer-fade-leave-to { opacity: 0; }

@media (max-width: 680px) {
  .settings-modal { grid-template-columns: 1fr; height: auto; max-height: 88vh; }
  .st-nav { flex-direction: row; overflow-x: auto; border-right: none; border-bottom: 1px solid var(--border); }
  .st-brand { display: none; }
}
</style>
