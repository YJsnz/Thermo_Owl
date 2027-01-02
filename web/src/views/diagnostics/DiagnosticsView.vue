<template>
  <section class="diag-page">
    <!-- Top 5-Card KPI Strip -->
    <div class="diag-kpis">
      <article class="hig-card diag-kpi">
        <span class="kpi-label">调度引擎 ADS v2</span>
        <strong class="kpi-val kpi-val--accent">EDF-VD</strong>
        <span class="kpi-sub">
          <span class="mode-dot" :class="hiCrit ? 'is-hi' : 'is-lo'"></span>
          {{ hiCrit ? 'HI 关键保护' : 'LO 常规混合' }}
        </span>
      </article>
      <article class="hig-card diag-kpi">
        <span class="kpi-label">关键期限错过 Miss</span>
        <strong class="kpi-val" :class="missCount > 0 ? 'is-bad' : 'is-ok'">
          {{ missCount }}
        </strong>
        <span class="kpi-sub">HI 关键任务截止时间违约</span>
      </article>
      <article class="hig-card diag-kpi">
        <span class="kpi-label">弹性推迟 / 丢帧</span>
        <strong class="kpi-val">{{ deferCount }} / {{ dropCount }}</strong>
        <span class="kpi-sub">OledUi / Log 弹性伸缩计数</span>
      </article>
      <article class="hig-card diag-kpi">
        <span class="kpi-label">采集抖动 p99</span>
        <strong class="kpi-val">{{ jitterMs.toFixed(1) }} ms</strong>
        <span class="kpi-sub">SensorTask 预算 {{ sensorQos ? '紧缩' : '标准' }}</span>
      </article>
      <article class="hig-card diag-kpi">
        <span class="kpi-label">CPU 利用率 U(t)</span>
        <strong class="kpi-val" :class="utilizationPct >= 82 ? 'is-bad' : utilizationPct >= 70 ? 'is-warm' : ''">
          {{ utilizationPct }}%
        </strong>
        <span class="kpi-sub">空闲堆 {{ heapFreeKb }} KB</span>
      </article>
    </div>

    <!-- Main 2-Column Mission Control -->
    <div class="diag-layout">
      <!-- Left Column: Live Gantt + Kernel Health -->
      <div class="diag-main">
        <div class="hig-card gantt-card">
          <div class="card-head">
            <div class="head-left">
              <h2 class="panel-title">九线程实时执行甘特图</h2>
              <span class="pill-tag">ADS v2 · EDF-VD</span>
              <span class="pill-tag" :class="hiCrit ? 'pill-tag--hi' : 'pill-tag--lo'">
                {{ hiCrit ? 'HI-CRIT 模式' : 'LO-CRIT 模式' }}
              </span>
              <span v-if="stopFlash > 0" class="pill-tag pill-tag--hi">STOP 抢占</span>
            </div>
            <div class="head-right">
              <span class="legend-chip"><i class="ld ld-hi"></i>HI 关键</span>
              <span class="legend-chip"><i class="ld ld-lo"></i>LO 弹性</span>
              <span class="legend-chip"><i class="ld ld-ghost"></i>降级/丢弃</span>
              <button
                type="button"
                class="gantt-pause-btn"
                :title="ganttPaused ? '继续滚动' : '暂停查看'"
                @click="ganttPaused = !ganttPaused"
              >
                {{ ganttPaused ? '继续' : '暂停' }}
              </button>
            </div>
          </div>

          <div
            ref="ganttWrapRef"
            class="gantt-wrap"
            @mousemove="onGanttMove"
            @mouseleave="hoveredRow = null"
          >
            <canvas ref="ganttCanvasRef" class="gantt-canvas"></canvas>
            <div
              v-if="hoveredThread"
              class="gantt-tooltip glass3d"
              :style="{ left: `${tooltipPos.x}px`, top: `${tooltipPos.y}px` }"
            >
              <div class="gt-title">
                <span>{{ hoveredThread.name }}</span>
                <span class="gt-crit" :class="hoveredThread.crit === 'HI' ? 'is-hi' : 'is-lo'">
                  {{ hoveredThread.crit }}
                </span>
              </div>
              <div class="gt-row"><span>周期 T</span><strong>{{ hoveredThread.period }} ms</strong></div>
              <div class="gt-row"><span>WCET C</span><strong>{{ hoveredThread.baseDur }} ms</strong></div>
              <div class="gt-row"><span>虚拟截止 VD</span><strong>{{ hoveredThread.vd }} ms</strong></div>
              <div class="gt-row"><span>栈高水位</span><strong>{{ hoveredThread.stackPct }}%</strong></div>
              <div class="gt-row"><span>当前状态</span><strong>{{ hoveredThread.stateLabel }}</strong></div>
            </div>
          </div>

          <!-- Synchronized U(t) Utilization Ribbon -->
          <div class="util-ribbon">
            <span class="ribbon-label">U(t) 实时负载</span>
            <svg class="ribbon-svg" viewBox="0 0 400 28" preserveAspectRatio="none">
              <line x1="0" y1="6" x2="400" y2="6" stroke="rgba(255,59,48,0.45)" stroke-width="1" stroke-dasharray="4 3" />
              <path :d="utilRibbonArea" fill="rgba(0, 122, 255, 0.14)" />
              <path :d="utilRibbonLine" fill="none" stroke="#007aff" stroke-width="1.8" />
            </svg>
            <span class="ribbon-val">{{ utilizationPct }}%</span>
          </div>
        </div>

        <!-- Lower Dual-Panel Kernel Health Deck -->
        <div class="health-deck">
          <div class="hig-card stack-card">
            <div class="card-head">
              <h2 class="panel-title">九线程栈高水位与运行态</h2>
              <span class="sub-meta">安全线 75% · 最大 {{ maxStackPct }}%</span>
            </div>
            <div class="stack-list">
              <div v-for="t in threadViews" :key="t.name" class="stack-row">
                <div class="stack-id">
                  <i class="crit-dot" :style="{ background: t.color }"></i>
                  <span class="stack-name">{{ t.name }}</span>
                </div>
                <div class="stack-track">
                  <div
                    class="stack-fill"
                    :class="{ 'stack-fill--warn': t.stackPct >= 75 }"
                    :style="{ width: `${t.stackPct}%`, background: t.stackPct >= 75 ? 'var(--ios-red)' : t.color }"
                  ></div>
                  <span class="stack-line" title="75% 安全阈值"></span>
                </div>
                <span class="stack-pct" :class="{ 'is-bad': t.stackPct >= 75 }">{{ t.stackPct }}%</span>
                <span class="state-chip" :class="t.stateClass">{{ t.stateLabel }}</span>
              </div>
            </div>
          </div>

          <div class="hig-card mem-card">
            <div class="card-head">
              <h2 class="panel-title">堆内存与 ADS 反馈</h2>
              <span class="sub-meta">余量 {{ heapFreeKb }} KB</span>
            </div>

            <div class="gauge-row">
              <svg class="arc-gauge" viewBox="0 0 120 72" aria-label="ADS 利用率仪表">
                <path
                  d="M 12 62 A 48 48 0 0 1 108 62"
                  fill="none"
                  stroke="rgba(120,120,128,0.2)"
                  stroke-width="10"
                  stroke-linecap="round"
                />
                <path
                  d="M 12 62 A 48 48 0 0 1 108 62"
                  fill="none"
                  :stroke="utilizationPct >= 82 ? '#ff3b30' : utilizationPct >= 70 ? '#ff9500' : '#007aff'"
                  stroke-width="10"
                  stroke-linecap="round"
                  :stroke-dasharray="arcDashArray"
                />
                <text x="60" y="54" text-anchor="middle" class="gauge-num">{{ utilizationPct }}%</text>
                <text x="60" y="68" text-anchor="middle" class="gauge-lbl">U(t) 反馈</text>
              </svg>

              <div class="share-stats">
                <div class="share-item">
                  <span>HI 关键占比</span>
                  <strong>{{ hiSharePct }}%</strong>
                </div>
                <div class="share-item">
                  <span>LO 弹性占比</span>
                  <strong>{{ Math.max(0, utilizationPct - hiSharePct) }}%</strong>
                </div>
                <div class="share-item">
                  <span>弹性系数</span>
                  <strong>{{ elasticScale.toFixed(1) }}×</strong>
                </div>
              </div>
            </div>

            <div class="heap-block">
              <div class="heap-head">
                <span>Heap Free 趋势</span>
                <span>安全底线 64 KB</span>
              </div>
              <svg class="heap-svg" viewBox="0 0 320 96" preserveAspectRatio="none">
                <path :d="heapAreaPath" fill="rgba(52, 199, 89, 0.16)" />
                <path :d="heapLinePath" fill="none" stroke="#34c759" stroke-width="2.2" />
                <line x1="0" y1="74" x2="320" y2="74" stroke="rgba(255,59,48,0.6)" stroke-width="1.2" stroke-dasharray="4 3" />
              </svg>
            </div>
          </div>
        </div>
      </div>

      <!-- Right Column: DeepSeek AI Scheduler Agent (ant-design-x-vue) -->
      <ConfigProvider :theme="antdTheme">
        <aside class="hig-card agent-card">
          <div class="agent-head">
            <div class="agent-title-wrap">
              <img class="agent-logo" src="/branding/product-symbol.png" alt="OwlLAB" />
              <span class="agent-name">DeepSeek 调度官</span>
            </div>
            <span class="agent-status" :class="{ 'is-live': aiOnline }">
              {{ aiOnline ? '在线' : 'Agent 就绪' }}
            </span>
          </div>

          <div class="tools-strip" aria-label="AI 已配备调度工具">
            <span class="tool-badge">inspect_tasks</span>
            <span class="tool-badge">elastic_throttle</span>
            <span class="tool-badge">switch_hi_crit</span>
            <span class="tool-badge">boost_sensor_qos</span>
          </div>

          <div ref="chatFeedRef" class="agent-feed" aria-live="polite">
            <template v-for="msg in chatMessages" :key="msg.id">
              <div v-if="msg.toolCall" class="tool-call-chip">
                <span class="tc-bolt">⚡</span>
                <span class="tc-text">
                  <code>{{ msg.toolCall.name }}({{ msg.toolCall.args }})</code>
                  <span class="tc-arrow">→</span>
                  {{ msg.toolCall.result }}
                </span>
              </div>
              <Bubble
                class="antx-bubble"
                :class="{ 'is-proactive': msg.proactive }"
                :placement="msg.role === 'user' ? 'end' : 'start'"
                :variant="msg.role === 'user' ? 'filled' : 'outlined'"
                :content="msg.proactive ? `【主动告警】${msg.text}` : msg.text"
                :typing="msg.role === 'assistant' ? { step: 2, interval: 22 } : false"
              />
            </template>
            <Bubble
              v-if="aiLoading"
              class="antx-bubble"
              placement="start"
              variant="outlined"
              :loading="true"
              content=""
            />
          </div>

          <Prompts
            class="antx-prompts"
            :items="promptItems"
            wrap
            @item-click="(info) => sendAgentPrompt(info?.data?.label)"
          />

          <Sender
            v-model:value="chatInput"
            class="antx-sender"
            :loading="aiLoading"
            placeholder="让 DeepSeek 监控或调度任务…"
            @submit="onSenderSubmit"
          />
        </aside>
      </ConfigProvider>
    </div>
  </section>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue'
import { ConfigProvider, theme as antdThemeTokens } from 'ant-design-vue'
import { Bubble, Prompts, Sender } from 'ant-design-x-vue'
import { requestSchedulerAgent } from '../../api/telemetryClient.js'
import { workbenchStore } from '../../stores/workbenchStore.js'

const baseThreads = [
  { name: 'StopGuard', crit: 'HI', color: '#ff3b30', period: 90, baseDur: 10, vd: 45, baseStack: 34 },
  { name: 'SensorTask', crit: 'HI', color: '#007aff', period: 110, baseDur: 22, vd: 68, baseStack: 52 },
  { name: 'MotionTask', crit: 'HI', color: '#ff9500', period: 130, baseDur: 25, vd: 80, baseStack: 58 },
  { name: 'KalmanTask', crit: 'HI', color: '#34c759', period: 145, baseDur: 18, vd: 92, baseStack: 61 },
  { name: 'ReconTask', crit: 'LO', color: '#af52de', period: 180, baseDur: 32, vd: 140, baseStack: 69 },
  { name: 'UartBridge', crit: 'HI', color: '#0a84ff', period: 120, baseDur: 16, vd: 76, baseStack: 48 },
  { name: 'OledUiTask', crit: 'LO', color: '#5856d6', period: 160, baseDur: 28, vd: 135, baseStack: 64 },
  { name: 'MqttTask', crit: 'LO', color: '#30b0c7', period: 210, baseDur: 24, vd: 160, baseStack: 55 },
  { name: 'LogTask', crit: 'LO', color: '#8e8e93', period: 250, baseDur: 20, vd: 200, baseStack: 41 },
]

// Live scheduler state controllable by AI Agent tools
const hiCrit = ref(false)
const burstLoad = ref(false)
const elasticScale = ref(1.0)
const sensorQos = ref(false)
const ganttPaused = ref(false)
const stopFlash = ref(0)

const ganttCanvasRef = ref(null)
const ganttWrapRef = ref(null)
const hoveredRow = ref(null)
const tooltipPos = reactive({ x: 12, y: 12 })

const aiOnline = ref(false)
const aiLoading = ref(false)
const chatInput = ref('')
const chatFeedRef = ref(null)
const utilHistory = ref([61, 62, 64, 63, 62, 65, 63, 62, 64, 63, 62, 63, 64, 63, 62, 63])

const promptItems = [
  { key: 'diag', label: '诊断当前性能' },
  { key: 'overload', label: '模拟过载并自动调度' },
  { key: 'elastic', label: '弹性降级保采集' },
  { key: 'reset', label: '恢复默认调度' },
]

const antdTheme = computed(() => ({
  algorithm:
    workbenchStore.theme === 'dark'
      ? antdThemeTokens.darkAlgorithm
      : antdThemeTokens.defaultAlgorithm,
  token: {
    colorPrimary: '#007aff',
    fontFamily: 'var(--font-sans)',
    borderRadius: 12,
    fontSize: 12,
  },
}))

const availableTools = [
  'inspect_tasks',
  'elastic_throttle',
  'switch_hi_crit',
  'boost_sensor_qos',
  'reset_scheduler',
]

let nextMsgId = 2
const chatMessages = ref([
  {
    id: 1,
    role: 'assistant',
    text: 'ADS v2 (EDF-VD) 内核运行正常：当前 9 线程无超时（Miss=0），采集抖动 1.2ms。我可以随时诊断任务或调用调度工具主动优化。',
  },
])

let rafId = null
let monitorTimer = null
let simTime = 0
let lastAlertSig = ''

const threadViews = computed(() =>
  baseThreads.map((th) => {
    const isLoThrottled =
      th.crit === 'LO' &&
      (th.name === 'OledUiTask' || th.name === 'LogTask' || th.name === 'MqttTask')
    const dropped = hiCrit.value && isLoThrottled
    const throttled = !dropped && elasticScale.value > 1.05 && isLoThrottled

    let stackPct = th.baseStack
    if (burstLoad.value && (th.name === 'ReconTask' || th.name === 'OledUiTask')) {
      stackPct += 10
    }
    if (dropped) {
      stackPct = Math.max(24, stackPct - 12)
    }

    let stateLabel = th.name === 'StopGuard' ? 'GUARD' : th.crit === 'HI' ? 'HI' : 'RUN'
    let stateClass = th.name === 'StopGuard' ? 'st-guard' : th.crit === 'HI' ? 'st-hi' : 'st-run'
    if (dropped) {
      stateLabel = 'DROP'
      stateClass = 'st-drop'
    } else if (throttled) {
      stateLabel = 'ELASTIC'
      stateClass = 'st-elastic'
    }

    return {
      ...th,
      stackPct: Math.min(96, stackPct),
      dropped,
      throttled,
      stateLabel,
      stateClass,
    }
  }),
)

const hoveredThread = computed(() =>
  hoveredRow.value !== null ? threadViews.value[hoveredRow.value] ?? null : null,
)

const maxStackPct = computed(() => Math.max(...threadViews.value.map((t) => t.stackPct)))

const hiSharePct = computed(() => (sensorQos.value ? 42 : 38))

const utilizationPct = computed(() => {
  let u = 63
  if (burstLoad.value) u += 24
  if (elasticScale.value > 1.05) u -= Math.round((elasticScale.value - 1) * 14)
  if (hiCrit.value) u -= 14
  if (sensorQos.value) u -= 2
  return Math.max(36, Math.min(97, u))
})

const missCount = computed(() => (burstLoad.value && !hiCrit.value && elasticScale.value <= 1.05 ? 2 : 0))
const deferCount = computed(() => (elasticScale.value > 1.05 ? Math.round((elasticScale.value - 1) * 12) + 5 : 5))
const dropCount = computed(() => (hiCrit.value ? 8 : burstLoad.value ? 4 : 2))

const jitterMs = computed(() => {
  let j = 1.2
  if (burstLoad.value) j += 2.6
  if (elasticScale.value > 1.05) j -= Math.min(1.5, (elasticScale.value - 1) * 1.4)
  if (hiCrit.value) j -= 1.0
  if (sensorQos.value) j -= 0.35
  return Math.max(0.6, j)
})

const heapFreeKb = computed(() => {
  let h = 112
  if (burstLoad.value) h -= 24
  if (hiCrit.value) h += 10
  return Math.max(66, h)
})

const arcDashArray = computed(() => {
  const totalLen = 150.8
  const fill = (Math.max(0, Math.min(100, utilizationPct.value)) / 100) * totalLen
  return `${fill.toFixed(1)} ${totalLen}`
})

const heapSeries = computed(() => {
  const base = heapFreeKb.value
  return [base + 14, base + 12, base + 9, base + 6, base + 4, base + 2, base + 3, base, base - 1, base, base + 2, base]
})

const heapLinePath = computed(() =>
  heapSeries.value
    .map((v, i) => {
      const x = (i / (heapSeries.value.length - 1)) * 320
      const y = 90 - ((v - 54) / 86) * 76
      return `${i === 0 ? 'M' : 'L'}${x.toFixed(1)},${y.toFixed(1)}`
    })
    .join(' '),
)

const heapAreaPath = computed(() => `${heapLinePath.value} L320,96 L0,96 Z`)

const utilRibbonLine = computed(() =>
  utilHistory.value
    .map((v, i) => {
      const x = (i / Math.max(1, utilHistory.value.length - 1)) * 400
      const y = 26 - ((v - 30) / 70) * 24
      return `${i === 0 ? 'M' : 'L'}${x.toFixed(1)},${y.toFixed(1)}`
    })
    .join(' '),
)

const utilRibbonArea = computed(() => `${utilRibbonLine.value} L400,28 L0,28 Z`)

function pushUtilSample() {
  const next = utilHistory.value.slice(1)
  next.push(utilizationPct.value)
  utilHistory.value = next
}

async function scrollChatToBottom() {
  await nextTick()
  if (chatFeedRef.value) {
    chatFeedRef.value.scrollTop = chatFeedRef.value.scrollHeight
  }
}

function executeLocalTool(prompt) {
  const q = prompt.trim()

  if (/过载|模拟|压测|自动调度/.test(q)) {
    burstLoad.value = true
    hiCrit.value = true
    elasticScale.value = 1.6
    sensorQos.value = true
    pushUtilSample()
    workbenchStore.showToast('AI 已模拟过载并切换 HI-CRIT + 弹性降级')
    return {
      toolCall: {
        name: 'switch_hi_crit',
        args: 'enabled=true, scale=1.6×',
        result: `已丢弃 LO 刷新，U(t) 稳控 ${utilizationPct.value}%，Miss=0`,
      },
      reply: `已注入高显示负载并主动介入调度：切换 EDF-VD 为 HI-CRIT 模式，将 OledUi / Log / Mqtt 周期弹性拉长至 1.6×，并紧缩 SensorTask 预算。当前关键任务 Miss=0，抖动压降至 ${jitterMs.value.toFixed(1)}ms。`,
    }
  }

  if (/弹性|降级|保采集|节能/.test(q)) {
    elasticScale.value = 1.8
    sensorQos.value = true
    pushUtilSample()
    workbenchStore.showToast('AI 已执行 elastic_throttle(1.8×)')
    return {
      toolCall: {
        name: 'elastic_throttle',
        args: 'scale=1.8×, boost_qos=true',
        result: `U(t) 降至 ${utilizationPct.value}%，抖动 ${jitterMs.value.toFixed(1)}ms`,
      },
      reply: `已对低关键度线程（OledUiTask / LogTask / MqttTask）应用 1.8× 弹性周期缩放，并提升 SensorTask 虚拟截止优先级，采集抖动降至 ${jitterMs.value.toFixed(1)}ms。`,
    }
  }

  if (/恢复|默认|复位|常规|lo/.test(q)) {
    burstLoad.value = false
    hiCrit.value = false
    elasticScale.value = 1.0
    sensorQos.value = false
    pushUtilSample()
    workbenchStore.showToast('AI 已恢复默认 LO-CRIT 调度')
    return {
      toolCall: {
        name: 'reset_scheduler',
        args: 'mode="LO-CRIT"',
        result: `U(t)=${utilizationPct.value}%，全线程恢复常规`,
      },
      reply: `已复位 ADS v2 至默认 LO-CRIT 混合关键模式：9 线程均恢复标称周期，当前利用率 ${utilizationPct.value}%，空闲堆 ${heapFreeKb.value} KB。`,
    }
  }

  return {
    toolCall: {
      name: 'inspect_tasks',
      args: 'window="600ms"',
      result: `Miss=${missCount.value}, U(t)=${utilizationPct.value}%, MaxStack=${maxStackPct.value}%`,
    },
    reply: `九线程巡检完成：当前为 ${hiCrit.value ? 'HI-CRIT' : 'LO-CRIT'} 模式，CPU 利用率 ${utilizationPct.value}%，采集抖动 ${jitterMs.value.toFixed(1)}ms，空闲堆 ${heapFreeKb.value} KB，栈高水位峰值 ${maxStackPct.value}%${maxStackPct.value >= 75 ? '（已逼近 75% 告警线，建议执行弹性降级）' : '（安全裕度充足）'}。`,
  }
}

async function sendAgentPrompt(text) {
  const prompt = String(text || '').trim()
  if (!prompt || aiLoading.value) return

  chatMessages.value.push({
    id: nextMsgId++,
    role: 'user',
    text: prompt,
  })
  await scrollChatToBottom()

  aiLoading.value = true
  try {
    const data = await requestSchedulerAgent({
      prompt,
      availableTools,
      telemetry: {
        mode: hiCrit.value ? 'HI-CRIT' : 'LO-CRIT',
        utilizationPct: utilizationPct.value,
        miss: missCount.value,
        defer: deferCount.value,
        drop: dropCount.value,
        jitterMs: jitterMs.value,
        heapFreeKb: heapFreeKb.value,
        maxStackPct: maxStackPct.value,
      },
    })
    if (typeof data?.reply === 'string' && data.reply.trim()) {
      aiOnline.value = true
      chatMessages.value.push({
        id: nextMsgId++,
        role: 'assistant',
        toolCall: data.toolCall || null,
        text: data.reply.trim(),
      })
    } else {
      aiOnline.value = false
      const res = executeLocalTool(prompt)
      chatMessages.value.push({
        id: nextMsgId++,
        role: 'assistant',
        toolCall: res.toolCall,
        text: res.reply,
      })
    }
  } catch {
    aiOnline.value = false
    const res = executeLocalTool(prompt)
    chatMessages.value.push({
      id: nextMsgId++,
      role: 'assistant',
      toolCall: res.toolCall,
      text: res.reply,
    })
  } finally {
    aiLoading.value = false
    await scrollChatToBottom()
  }
}

function onSenderSubmit(val) {
  const text = typeof val === 'string' && val.trim() ? val : chatInput.value
  chatInput.value = ''
  sendAgentPrompt(text)
}

function checkKernelProactiveAlert() {
  pushUtilSample()
  const sig = `${utilizationPct.value >= 82}-${maxStackPct.value >= 75}-${missCount.value > 0}`
  if (sig === 'false-false-false' || sig === lastAlertSig) return
  lastAlertSig = sig

  const msg = `检测到内核压力升高：U(t)=${utilizationPct.value}%，最大栈水位 ${maxStackPct.value}%，Miss=${missCount.value}。建议回复「弹性降级保采集」让我主动介入。`
  chatMessages.value.push({
    id: nextMsgId++,
    role: 'assistant',
    proactive: true,
    text: msg,
  })
  scrollChatToBottom()
}

watch(
  () => workbenchStore.emergencyStopSeq,
  () => {
    stopFlash.value = 90
    hiCrit.value = true
    elasticScale.value = 1.6
    pushUtilSample()
    chatMessages.value.push({
      id: nextMsgId++,
      role: 'assistant',
      proactive: true,
      toolCall: {
        name: 'switch_hi_crit',
        args: 'trigger="STOP_GUARD"',
        result: '已抢占 LO 线程，保障急停响应 < 1ms',
      },
      text: '收到全局 STOP 急停信号，StopGuard 已在 0.8ms 内抢占低优先级任务并切入 HI-CRIT 保护态。',
    })
    scrollChatToBottom()
  },
)

function onGanttMove(ev) {
  const wrap = ganttWrapRef.value
  if (!wrap) return
  const rect = wrap.getBoundingClientRect()
  const y = ev.clientY - rect.top
  const rulerH = 22
  if (y < rulerH) {
    hoveredRow.value = null
    return
  }
  const rowH = (rect.height - rulerH) / threadViews.value.length
  const idx = Math.floor((y - rulerH) / rowH)
  if (idx >= 0 && idx < threadViews.value.length) {
    hoveredRow.value = idx
    tooltipPos.x = Math.min(Math.max(12, ev.clientX - rect.left + 16), rect.width - 196)
    tooltipPos.y = Math.min(Math.max(8, y - 24), rect.height - 144)
  } else {
    hoveredRow.value = null
  }
}

function drawGantt() {
  const canvas = ganttCanvasRef.value
  const wrap = ganttWrapRef.value
  if (!canvas || !wrap) return
  const rect = wrap.getBoundingClientRect()
  const dpr = window.devicePixelRatio || 1
  const w = Math.max(300, Math.floor(rect.width))
  const h = Math.max(240, Math.floor(rect.height))
  if (canvas.width !== w * dpr || canvas.height !== h * dpr) {
    canvas.width = w * dpr
    canvas.height = h * dpr
  }
  const ctx = canvas.getContext('2d')
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  ctx.clearRect(0, 0, w, h)

  const isDark = workbenchStore.theme === 'dark'
  const labelW = 122
  const rulerH = 22
  const plotW = w - labelW - 14
  const rowH = (h - rulerH) / threadViews.value.length
  const winMs = 600
  const tStart = simTime - winMs

  // Top time ruler
  ctx.fillStyle = isDark ? 'rgba(255,255,255,0.04)' : 'rgba(15,23,42,0.035)'
  ctx.fillRect(0, 0, w, rulerH)
  ctx.font = '10px "MiSans", -apple-system, sans-serif'
  ctx.textBaseline = 'middle'
  ctx.fillStyle = isDark ? '#98989f' : '#6e6e73'
  for (let ms = 0; ms <= 600; ms += 150) {
    const x = labelW + (ms / winMs) * plotW
    ctx.strokeStyle = isDark ? 'rgba(255,255,255,0.06)' : 'rgba(15,23,42,0.06)'
    ctx.beginPath()
    ctx.moveTo(x, rulerH)
    ctx.lineTo(x, h)
    ctx.stroke()
    ctx.textAlign = ms === 600 ? 'right' : ms === 0 ? 'left' : 'center'
    ctx.fillText(ms === 600 ? 'NOW' : `-${600 - ms}ms`, x, rulerH / 2)
  }

  // Rows + capsules
  threadViews.value.forEach((th, idx) => {
    const y = rulerH + idx * rowH
    if (hoveredRow.value === idx) {
      ctx.fillStyle = isDark ? 'rgba(10,132,255,0.14)' : 'rgba(0,122,255,0.08)'
      ctx.fillRect(0, y, w, rowH)
    } else if (idx % 2 === 0) {
      ctx.fillStyle = isDark ? 'rgba(255,255,255,0.025)' : 'rgba(15,23,42,0.02)'
      ctx.fillRect(0, y, w, rowH)
    }

    // Criticality badge in gutter
    const isHi = th.crit === 'HI'
    ctx.fillStyle = isHi ? 'rgba(255,59,48,0.16)' : 'rgba(142,142,147,0.16)'
    ctx.beginPath()
    ctx.roundRect(8, y + rowH / 2 - 7, 22, 14, 4)
    ctx.fill()
    ctx.font = '600 9px "MiSans", -apple-system, sans-serif'
    ctx.fillStyle = isHi ? (isDark ? '#ff8a82' : '#c91810') : (isDark ? '#a1a1aa' : '#6e6e73')
    ctx.textAlign = 'center'
    ctx.fillText(th.crit, 19, y + rowH / 2 + 0.5)

    // Thread name
    ctx.font = '500 11px "MiSans", -apple-system, sans-serif'
    ctx.fillStyle = isDark ? '#e5e5ea' : '#2c2c2e'
    ctx.textAlign = 'left'
    ctx.fillText(th.name, 36, y + rowH / 2 + 0.5)

    // Period scaled when elastic throttling is active
    const effPeriod = th.throttled ? th.period * elasticScale.value : th.period
    const durMul = burstLoad.value && (th.name === 'OledUiTask' || th.name === 'ReconTask') ? 1.75 : 1
    const dur = th.baseDur * durMul
    const first = Math.floor(tStart / effPeriod) * effPeriod

    for (let s = first; s < simTime + effPeriod; s += effPeriod) {
      const start = s + (idx % 3) * 9
      const end = start + dur
      const x1 = labelW + ((start - tStart) / winMs) * plotW
      const x2 = labelW + ((end - tStart) / winMs) * plotW
      if (x2 < labelW || x1 > w - 14) continue

      const drawX = Math.max(labelW, x1)
      const drawW = Math.min(w - 14, x2) - drawX
      if (drawW <= 2) continue

      const cy = y + 5
      const ch = rowH - 10
      const isGhost = th.dropped || (th.throttled && Math.round(s / effPeriod) % 2 === 1)

      if (isGhost) {
        ctx.save()
        ctx.setLineDash([3, 3])
        ctx.strokeStyle = isDark ? 'rgba(161,161,170,0.45)' : 'rgba(110,110,115,0.45)'
        ctx.lineWidth = 1.2
        ctx.beginPath()
        ctx.roundRect(drawX, cy, drawW, ch, 5)
        ctx.stroke()
        ctx.restore()
      } else {
        const grad = ctx.createLinearGradient(drawX, cy, drawX, cy + ch)
        grad.addColorStop(0, th.color)
        grad.addColorStop(1, `${th.color}cc`)
        ctx.fillStyle = grad
        ctx.beginPath()
        ctx.roundRect(drawX, cy, drawW, ch, 5)
        ctx.fill()
      }
    }
  })

  // Glowing NOW playhead
  const nowX = labelW + plotW
  ctx.strokeStyle = 'rgba(0, 122, 255, 0.7)'
  ctx.lineWidth = 1.8
  ctx.beginPath()
  ctx.moveTo(nowX, rulerH)
  ctx.lineTo(nowX, h)
  ctx.stroke()

  if (stopFlash.value > 0) {
    ctx.fillStyle = 'rgba(255, 59, 48, 0.14)'
    ctx.fillRect(labelW, rulerH, plotW, h - rulerH)
    stopFlash.value -= 1
  }
}

function loop() {
  if (!ganttPaused.value) {
    simTime += 2.2
  }
  drawGantt()
  rafId = requestAnimationFrame(loop)
}

onMounted(() => {
  rafId = requestAnimationFrame(loop)
  monitorTimer = setInterval(() => {
    checkKernelProactiveAlert()
  }, 10000)
})

onBeforeUnmount(() => {
  if (rafId !== null) {
    cancelAnimationFrame(rafId)
    rafId = null
  }
  if (monitorTimer) {
    clearInterval(monitorTimer)
    monitorTimer = null
  }
})
</script>

<style scoped>
.diag-page {
  display: flex;
  flex-direction: column;
  gap: 14px;
}

.diag-kpis {
  display: grid;
  grid-template-columns: repeat(5, minmax(0, 1fr));
  gap: 12px;
}

.diag-kpi {
  padding: 13px 15px;
  display: flex;
  flex-direction: column;
  gap: 3px;
}

.kpi-label {
  font-size: 0.72rem;
  color: var(--muted);
  font-weight: 500;
}

.kpi-val {
  font-family: var(--font-pixel);
  font-size: 1.75rem;
  font-weight: 400;
  letter-spacing: 0.02em;
  line-height: 1.05;
  color: var(--ink);
}

.kpi-val--accent {
  color: var(--ios-blue);
}

.kpi-val.is-ok { color: var(--ios-green); }
.kpi-val.is-warm { color: var(--ios-orange); }
.kpi-val.is-bad { color: var(--ios-red); }

.kpi-sub {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  font-size: 0.69rem;
  color: var(--muted);
}

.mode-dot {
  width: 6px;
  height: 6px;
  border-radius: 50%;
}
.mode-dot.is-lo { background: var(--ios-green); }
.mode-dot.is-hi { background: var(--ios-red); }

.diag-layout {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 336px;
  gap: 14px;
  align-items: start;
}

.diag-main {
  display: flex;
  flex-direction: column;
  gap: 14px;
}

.gantt-card {
  padding: 16px;
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.card-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  flex-wrap: wrap;
}

.head-left,
.head-right {
  display: inline-flex;
  align-items: center;
  gap: 7px;
  flex-wrap: wrap;
}

.panel-title {
  margin: 0;
  font-size: 0.88rem;
  font-weight: 600;
  letter-spacing: -0.01em;
}

.sub-meta {
  font-size: 0.7rem;
  color: var(--muted);
}

.pill-tag {
  padding: 2px 8px;
  border-radius: 999px;
  font-size: 0.66rem;
  font-weight: 600;
  background: var(--accent-soft);
  color: var(--ios-blue);
}

.pill-tag--lo { background: var(--success-soft); color: var(--success); }
.pill-tag--hi { background: var(--danger-soft); color: var(--danger); }

.legend-chip {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  font-size: 0.68rem;
  color: var(--muted);
}

.ld {
  width: 9px;
  height: 9px;
  border-radius: 3px;
}
.ld-hi { background: #ff3b30; }
.ld-lo { background: #5856d6; }
.ld-ghost { border: 1px dashed var(--muted); background: transparent; }

.gantt-pause-btn {
  padding: 3px 9px;
  border-radius: 999px;
  border: 1px solid var(--border-strong);
  background: var(--surface-muted);
  color: var(--ink-soft);
  font-size: 0.68rem;
  font-weight: 600;
  cursor: pointer;
}

.gantt-wrap {
  position: relative;
  width: 100%;
  height: 296px;
  border-radius: 14px;
  border: 1px solid var(--border);
  overflow: hidden;
  background: var(--surface-muted);
}

.gantt-canvas {
  width: 100%;
  height: 100%;
  display: block;
}

.gantt-tooltip {
  position: absolute;
  min-width: 170px;
  padding: 9px 11px;
  border-radius: 12px;
  color: #f5f5f7;
  font-size: 0.72rem;
  pointer-events: none;
  z-index: 10;
}

.gt-title {
  display: flex;
  justify-content: space-between;
  align-items: center;
  font-weight: 700;
  margin-bottom: 4px;
  color: #7dd3fc;
}

.gt-crit {
  padding: 1px 5px;
  border-radius: 4px;
  font-size: 0.62rem;
}
.gt-crit.is-hi { background: rgba(255,59,48,0.3); color: #ff9b95; }
.gt-crit.is-lo { background: rgba(142,142,147,0.3); color: #d1d1d6; }

.gt-row {
  display: flex;
  justify-content: space-between;
  line-height: 1.5;
}

.util-ribbon {
  display: grid;
  grid-template-columns: 82px 1fr 38px;
  align-items: center;
  gap: 8px;
  padding-top: 6px;
  border-top: 1px solid var(--border);
}

.ribbon-label {
  font-size: 0.7rem;
  color: var(--muted);
  font-weight: 500;
}

.ribbon-svg {
  width: 100%;
  height: 26px;
  display: block;
}

.ribbon-val {
  text-align: right;
  font-family: var(--font-pixel);
  font-size: 1rem;
  color: var(--ios-blue);
}

.health-deck {
  display: grid;
  grid-template-columns: 1.15fr 0.85fr;
  gap: 14px;
}

.stack-card,
.mem-card {
  padding: 15px;
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.stack-list {
  display: flex;
  flex-direction: column;
  gap: 7px;
}

.stack-row {
  display: grid;
  grid-template-columns: 92px 1fr 34px 48px;
  align-items: center;
  gap: 8px;
  font-size: 0.72rem;
}

.stack-id {
  display: inline-flex;
  align-items: center;
  gap: 6px;
}

.crit-dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  flex-shrink: 0;
}

.stack-name {
  color: var(--ink-soft);
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}

.stack-track {
  position: relative;
  height: 7px;
  border-radius: 999px;
  background: var(--surface-muted);
  overflow: hidden;
}

.stack-fill {
  height: 100%;
  border-radius: 999px;
  transition: width 260ms ease;
}

.stack-line {
  position: absolute;
  top: 0;
  bottom: 0;
  left: 75%;
  width: 1.5px;
  background: var(--ios-red);
}

.stack-pct {
  text-align: right;
  font-weight: 600;
  font-size: 0.7rem;
}
.stack-pct.is-bad { color: var(--ios-red); }

.state-chip {
  text-align: center;
  padding: 1px 4px;
  border-radius: 5px;
  font-size: 0.6rem;
  font-weight: 700;
  letter-spacing: 0.02em;
}
.st-guard { background: var(--danger-soft); color: var(--danger); }
.st-hi { background: var(--accent-soft); color: var(--ios-blue); }
.st-run { background: var(--success-soft); color: var(--success); }
.st-elastic { background: var(--warning-soft); color: var(--warning); }
.st-drop { background: var(--surface-muted); color: var(--muted); }

.gauge-row {
  display: grid;
  grid-template-columns: 120px 1fr;
  align-items: center;
  gap: 10px;
}

.arc-gauge {
  width: 120px;
  height: 72px;
}

.gauge-num {
  font-family: var(--font-pixel);
  font-size: 20px;
  fill: var(--ink);
}

.gauge-lbl {
  font-family: var(--font-sans);
  font-size: 9px;
  fill: var(--muted);
}

.share-stats {
  display: flex;
  flex-direction: column;
  gap: 5px;
}

.share-item {
  display: flex;
  justify-content: space-between;
  font-size: 0.72rem;
  color: var(--ink-soft);
}

.heap-block {
  padding-top: 8px;
  border-top: 1px solid var(--border);
}

.heap-head {
  display: flex;
  justify-content: space-between;
  font-size: 0.69rem;
  color: var(--muted);
  margin-bottom: 4px;
}

.heap-svg {
  width: 100%;
  height: 86px;
  display: block;
}

/* ===== AI Scheduler Agent Card ===== */
.agent-card {
  padding: 13px;
  display: flex;
  flex-direction: column;
  gap: 9px;
  position: sticky;
  top: 16px;
}

.agent-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}

.agent-title-wrap {
  display: inline-flex;
  align-items: center;
  gap: 7px;
}

.agent-logo {
  width: 20px;
  height: 20px;
  border-radius: 5px;
  object-fit: contain;
}

.agent-name {
  font-size: 0.84rem;
  font-weight: 600;
  color: var(--ink);
}

.agent-status {
  padding: 2px 7px;
  border-radius: 999px;
  font-size: 0.65rem;
  font-weight: 600;
  color: var(--ios-blue);
  background: var(--accent-soft);
}

.agent-status.is-live {
  color: var(--success);
  background: var(--success-soft);
}

.tools-strip {
  display: flex;
  flex-wrap: wrap;
  gap: 4px;
}

.tool-badge {
  padding: 2px 6px;
  border-radius: 6px;
  font-family: var(--font-pixel);
  font-size: 0.72rem;
  letter-spacing: 0.02em;
  color: var(--ink-soft);
  background: var(--surface-muted);
  border: 1px solid var(--border);
}

.agent-feed {
  display: flex;
  flex-direction: column;
  gap: 8px;
  height: 368px;
  overflow-y: auto;
  padding: 2px;
  scrollbar-width: thin;
}

.tool-call-chip {
  display: flex;
  align-items: flex-start;
  gap: 5px;
  padding: 5px 8px;
  border-radius: 8px;
  font-size: 0.67rem;
  line-height: 1.4;
  color: var(--ink-soft);
  background: var(--accent-soft);
  border: 1px solid rgba(0, 122, 255, 0.2);
}

.tool-call-chip code {
  font-family: var(--font-mono);
  font-size: 0.64rem;
  color: var(--ios-blue);
}

.tc-arrow {
  margin: 0 3px;
  color: var(--muted);
}

.antx-bubble :deep(.ant-bubble-content) {
  font-family: var(--font-sans);
  font-size: 0.73rem;
  line-height: 1.5;
  padding: 7px 10px;
  min-height: 0;
}

.antx-bubble.is-proactive :deep(.ant-bubble-content) {
  border-color: rgba(255, 149, 0, 0.45);
  background: rgba(255, 149, 0, 0.08);
}

.antx-prompts :deep(.ant-prompts-list) {
  gap: 5px;
}

.antx-prompts :deep(.ant-prompts-item) {
  padding: 3px 9px;
  border-radius: 999px;
  font-size: 0.68rem;
  min-height: 0;
}

.antx-sender :deep(.ant-sender-content) {
  padding: 4px 8px;
}

@media (max-width: 1120px) {
  .diag-kpis {
    grid-template-columns: repeat(2, minmax(0, 1fr));
  }
  .diag-layout {
    grid-template-columns: 1fr;
  }
  .health-deck {
    grid-template-columns: 1fr;
  }
  .agent-card {
    position: static;
  }
}
</style>
