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
              <h2 class="panel-title">{{ mainView === 'timeline' ? '九线程调度示意甘特图 (SIM)' : 'IPC 线程通信与资源拓扑 (SIM)' }}</h2>
              <span class="pill-tag" :class="isLiveOs ? (isLiveOsActive ? 'pill-tag--lo' : 'pill-tag--hi') : ''">
                {{ !isLiveOs ? 'ADS v2 · EDF-VD · SIM' : (workbenchStore.streamStatus !== 'open' ? 'DISCONNECTED · 实测断流' : (isOsStale ? 'STALE · 设备超时' : 'LIVE · 板端事件（甘特为SIM）')) }}
              </span>
              <span class="pill-tag" :class="hiCrit ? 'pill-tag--hi' : 'pill-tag--lo'">
                {{ hiCrit ? 'HI-CRIT 模式' : 'LO-CRIT 模式' }}
              </span>
              <span v-if="stopFlash > 0" class="pill-tag pill-tag--hi">STOP 抢占 (SIM)</span>
            </div>
            <div class="head-right">
              <div class="mini-seg" role="tablist" aria-label="视图切换">
                <button
                  type="button"
                  class="mini-seg-btn"
                  :class="{ 'is-active': mainView === 'timeline' }"
                  @click="mainView = 'timeline'"
                >
                  时间轴
                </button>
                <button
                  type="button"
                  class="mini-seg-btn"
                  :class="{ 'is-active': mainView === 'ipc' }"
                  @click="mainView = 'ipc'"
                >
                  IPC 拓扑
                </button>
              </div>
              <button
                v-if="mainView === 'timeline'"
                type="button"
                class="gantt-pause-btn"
                :title="ganttPaused ? '继续滚动' : '暂停查看'"
                @click="ganttPaused = !ganttPaused"
              >
                {{ ganttPaused ? '继续' : '暂停' }}
              </button>
            </div>
          </div>

          <!-- View 1: True RTOS Gantt (CPU0 strip + VD flags + Flow arrows) -->
          <div
            v-show="mainView === 'timeline'"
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

          <!-- View 2: IPC Actor & Resource Topology -->
          <div v-if="mainView === 'ipc'" class="ipc-wrap">
            <svg class="ipc-svg" viewBox="0 0 640 300" aria-label="九线程 IPC 通信拓扑图">
              <defs>
                <filter id="glow-dot" x="-50%" y="-50%" width="200%" height="200%">
                  <feGaussianBlur stdDeviation="2.2" result="blur" />
                  <feMerge>
                    <feMergeNode in="blur" />
                    <feMergeNode in="SourceGraphic" />
                  </feMerge>
                </filter>
              </defs>

              <!-- Column labels -->
              <text x="90" y="20" text-anchor="middle" class="ipc-col-lbl">HI 关键线程</text>
              <text x="320" y="20" text-anchor="middle" class="ipc-col-lbl">内核 IPC / 同步原语</text>
              <text x="546" y="20" text-anchor="middle" class="ipc-col-lbl">LO 弹性线程</text>

              <!-- Links + animated packet dots -->
              <g v-for="lnk in ipcLinks" :key="lnk.id" :class="{ 'is-dim': lnk.dim }">
                <path
                  :id="`ipc-p-${lnk.id}`"
                  :d="lnk.d"
                  fill="none"
                  :stroke="lnk.color"
                  :stroke-width="lnk.dim ? 1.2 : 1.8"
                  :stroke-dasharray="lnk.dim ? '4 4' : 'none'"
                  :opacity="lnk.dim ? 0.35 : 0.72"
                />
                <circle
                  v-if="!lnk.dim"
                  r="3.2"
                  :fill="lnk.color"
                  filter="url(#glow-dot)"
                >
                  <animateMotion :dur="lnk.dur" repeatCount="indefinite" :path="lnk.d" />
                </circle>
              </g>

              <!-- Nodes -->
              <g v-for="n in ipcNodes" :key="n.id" :transform="`translate(${n.x}, ${n.y})`" :class="{ 'is-dim': n.dim }">
                <rect
                  :x="-n.w / 2"
                  :y="-n.h / 2"
                  :width="n.w"
                  :height="n.h"
                  :rx="n.hub ? 8 : 11"
                  class="ipc-node-bg"
                  :stroke="n.color"
                  :stroke-width="n.hub ? 1.4 : 1.6"
                  :stroke-dasharray="n.dim ? '4 3' : 'none'"
                />
                <circle v-if="!n.hub" :cx="-n.w / 2 + 12" cy="0" r="4" :fill="n.color" />
                <text
                  :x="n.hub ? 0 : 4"
                  y="4"
                  text-anchor="middle"
                  class="ipc-node-txt"
                >
                  {{ n.label }}
                </text>
              </g>
            </svg>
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

          <!-- Item 4: Kernel Event Log Ticker -->
          <div class="kernel-log" aria-label="内核调度事件轨">
            <div v-for="ev in kernelEvents" :key="ev.id" class="kl-row">
              <span class="kl-ts">{{ ev.ts }}</span>
              <span class="kl-tag" :class="`kl-tag--${ev.level}`">{{ ev.tag }}</span>
              <span class="kl-msg">{{ ev.detail }}</span>
            </div>
          </div>
        </div>

        <!-- Lower Dual-Panel Kernel Health Deck -->
        <div class="health-deck">
          <div class="hig-card stack-card">
            <div class="card-head">
              <h2 class="panel-title">
                {{ leftDeckView === 'stack' ? '九线程栈高水位与运行态' : 'SensorTask 抖动与响应分布' }}
              </h2>
              <div class="mini-seg" role="tablist" aria-label="左下卡片切换">
                <button
                  type="button"
                  class="mini-seg-btn"
                  :class="{ 'is-active': leftDeckView === 'stack' }"
                  @click="leftDeckView = 'stack'"
                >
                  栈水位
                </button>
                <button
                  type="button"
                  class="mini-seg-btn"
                  :class="{ 'is-active': leftDeckView === 'jitter' }"
                  @click="leftDeckView = 'jitter'"
                >
                  抖动分布
                </button>
              </div>
            </div>

            <div v-if="leftDeckView === 'stack'" class="stack-list">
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

            <!-- Item 3: SensorTask Period Jitter Scatter Plot -->
            <div v-else class="jitter-view">
              <svg class="jitter-svg" viewBox="0 0 360 156" aria-label="周期抖动散点分布图">
                <!-- Deadline 5.0ms -->
                <line x1="28" y1="18" x2="352" y2="18" stroke="rgba(255,59,48,0.75)" stroke-width="1.2" stroke-dasharray="4 3" />
                <text x="352" y="13" text-anchor="end" class="j-lbl j-lbl--red">Deadline 5.0ms</text>
                <!-- p99 -->
                <line x1="28" :y1="jitterY(jitterStats.p99)" x2="352" :y2="jitterY(jitterStats.p99)" stroke="rgba(255,149,0,0.8)" stroke-width="1" stroke-dasharray="3 3" />
                <text x="24" :y="jitterY(jitterStats.p99) + 3" text-anchor="end" class="j-lbl j-lbl--orange">p99</text>
                <!-- p50 -->
                <line x1="28" :y1="jitterY(jitterStats.p50)" x2="352" :y2="jitterY(jitterStats.p50)" stroke="rgba(0,122,255,0.65)" stroke-width="1" stroke-dasharray="3 3" />
                <text x="24" :y="jitterY(jitterStats.p50) + 3" text-anchor="end" class="j-lbl j-lbl--blue">p50</text>
                <!-- Base axis -->
                <line x1="28" y1="140" x2="352" y2="140" stroke="rgba(120,120,128,0.3)" stroke-width="1" />
                <text x="24" y="143" text-anchor="end" class="j-lbl">0</text>
                <!-- Scatter points -->
                <circle
                  v-for="(pt, idx) in jitterSamples"
                  :key="idx"
                  :cx="32 + (idx / Math.max(1, jitterSamples.length - 1)) * 316"
                  :cy="jitterY(pt)"
                  r="2.4"
                  :fill="pt > 3.6 ? '#ff3b30' : pt > jitterStats.p99 ? '#ff9500' : '#007aff'"
                  opacity="0.78"
                />
              </svg>
              <div class="jitter-pills">
                <span class="jp">p50 <strong>{{ jitterStats.p50.toFixed(2) }}ms</strong></span>
                <span class="jp">p99 <strong>{{ jitterStats.p99.toFixed(2) }}ms</strong></span>
                <span class="jp">Max <strong>{{ jitterStats.max.toFixed(2) }}ms</strong></span>
                <span class="jp jp--ok">余量 <strong>{{ Math.max(0, 5.0 - jitterStats.max).toFixed(2) }}ms</strong></span>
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

      <!-- Right Column: DeepSeek AI Scheduler Agent + Device Link Card -->
      <div class="diag-sidebar">
        <ConfigProvider :theme="antdTheme">
          <aside class="hig-card agent-card">
          <div class="agent-head">
            <div class="agent-title-wrap">
              <OwlMascot :size="30" />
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

        <section class="hig-card device-link-card" aria-label="设备连接与链路状态">
          <div class="card-head">
            <h2 class="panel-title">设备连接与链路</h2>
            <span class="pill-tag" :class="workbenchStore.backendOnline ? 'pill-tag--lo' : ''">
              {{ workbenchStore.backendOnline ? '后端已连' : 'SIM 预演' }}
            </span>
          </div>
          <div class="dev-list">
            <div class="dev-row">
              <span class="dev-dot" :class="workbenchStore.backendOnline && workbenchStore.hi3861Online === true ? 'is-ok' : 'is-sim'"></span>
              <div class="dev-meta">
                <span class="dev-name">Hi3861 主控板</span>
                <span class="dev-sub">LiteOS-M · 9 线程</span>
              </div>
              <span class="dev-badge" :class="workbenchStore.backendOnline && workbenchStore.hi3861Online === true ? 'is-ok' : 'is-sim'">
                {{ workbenchStore.backendOnline ? (workbenchStore.hi3861Online === true ? '在线' : workbenchStore.hi3861Online === false ? '离线' : '未知') : '未知 (SIM)' }}
              </span>
            </div>
            <div class="dev-row">
              <span class="dev-dot" :class="workbenchStore.backendOnline && workbenchStore.esp32Online === true ? 'is-ok' : 'is-sim'"></span>
              <div class="dev-meta">
                <span class="dev-name">ESP32 彩屏终端</span>
                <span class="dev-sub">UART {{ workbenchStore.settings.baudRate }} · ST7796S</span>
              </div>
              <span class="dev-badge" :class="workbenchStore.backendOnline && workbenchStore.esp32Online === true ? 'is-ok' : 'is-sim'">
                {{ workbenchStore.backendOnline ? (workbenchStore.esp32Online === true ? '在线' : workbenchStore.esp32Online === false ? '离线' : '未知') : '未知 (SIM)' }}
              </span>
            </div>
            <div class="dev-row">
              <span class="dev-dot" :class="workbenchStore.backendOnline && workbenchStore.mqttConnected ? 'is-ok' : 'is-sim'"></span>
              <div class="dev-meta">
                <span class="dev-name">FastAPI / MQTT</span>
                <span class="dev-sub">同源 /api 代理</span>
              </div>
              <span class="dev-badge" :class="workbenchStore.backendOnline && workbenchStore.mqttConnected ? 'is-ok' : 'is-sim'">
                {{ workbenchStore.backendOnline ? (workbenchStore.mqttConnected ? 'MQTT 已连' : 'MQTT 未连') : 'SIM 回退' }}
              </span>
            </div>
            <div class="dev-row">
              <span class="dev-dot is-sim"></span>
              <div class="dev-meta">
                <span class="dev-name">I²C / PWM 总线</span>
                <span class="dev-sub">OLED · DHT11 · BH1750 · 云台</span>
              </div>
              <span class="dev-badge is-sim">未接实测</span>
            </div>
          </div>
        </section>
      </div>
    </div>
  </section>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue'
import { ConfigProvider, theme as antdThemeTokens } from 'ant-design-vue'
import { Bubble, Prompts, Sender } from 'ant-design-x-vue'
import OwlMascot from '../../components/OwlMascot.vue'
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
const mainView = ref('timeline')
const leftDeckView = ref('stack')
const hiCrit = ref(false)
const burstLoad = ref(false)
const elasticScale = ref(1.0)
const sensorQos = ref(false)
const ganttPaused = ref(false)
const stopFlash = ref(0)

const kernelEvents = ref([
  { id: 1, ts: '+00:00.120', tag: 'ADS_V2', level: 'ok', detail: 'EDF-VD mixed-crit scheduler initialized (9 threads)' },
  { id: 2, ts: '+00:00.264', tag: 'IPC', level: 'info', detail: 'EnvQueue & UartRingBuf bound; I2C Mutex ready' },
  { id: 3, ts: '+00:00.418', tag: 'VD_OK', level: 'ok', detail: 'HI task set passed virtual deadline check (Miss=0)' },
])
let nextEvId = 4
const nowOsTickMs = ref(Date.now())
const isLiveOs = computed(() => workbenchStore.liveOsEvents.length > 0)
const isOsStale = computed(() => isLiveOs.value && workbenchStore.lastOsEventMs > 0 && nowOsTickMs.value - workbenchStore.lastOsEventMs > 15000)
const isLiveOsActive = computed(() => isLiveOs.value && workbenchStore.streamStatus === 'open' && !isOsStale.value)

function formatOsEvent(ev, fallbackId) {
  const p = ev?.payload || ev
  const task = p?.task || 'Task'
  const reason = p?.reason || 'run'
  const dur =
    typeof p?.finish_ms === 'number' && typeof p?.start_ms === 'number'
      ? `${(p.finish_ms - p.start_ms).toFixed(1)}ms`
      : ''
  const ts = typeof p?.t_mono_ms === 'number' ? `+${(p.t_mono_ms / 1000).toFixed(2)}s` : '+LIVE'
  const isWarn = reason === 'miss' || reason === 'deadline_miss' || reason === 'overrun'
  return {
    id: ev?.event_id ?? fallbackId,
    ts,
    tag: isLiveOsActive.value ? 'LIVE' : 'STALE',
    level: isWarn ? 'warn' : 'ok',
    detail: `${task} (${reason}) ${dur}`.trim(),
  }
}

watch(
  () => [workbenchStore.liveOsSeq, workbenchStore.streamStatus],
  () => {
    if (workbenchStore.liveOsEvents.length === 0) return
    const latest = workbenchStore.liveOsEvents.slice(-3).reverse()
    kernelEvents.value = latest.map((ev) => formatOsEvent(ev, nextEvId++))
  },
  { immediate: true },
)

function pushKernelEvent(tag, detail, level = 'info') {
  if (isLiveOs.value) return
  const s = (simTime / 1000).toFixed(3).padStart(6, '0')
  kernelEvents.value = [
    { id: nextEvId++, ts: `+00:${s}`, tag, level, detail },
    ...kernelEvents.value,
  ].slice(0, 3)
}

function seedJitter(target = 1.2) {
  return Array.from({ length: 64 }, (_, i) => {
    const wave = Math.sin(i * 0.7) * 0.25 + Math.cos(i * 1.9) * 0.18
    return Number(Math.max(0.35, Math.min(4.8, target * 0.65 + wave + (i % 13 === 0 ? 0.55 : 0))).toFixed(2))
  })
}
const jitterSamples = ref(seedJitter(1.2))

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
    text: '[SIM 演示模式] ADS v2 (EDF-VD) 示意数据已就绪：当前 9 线程参数为前端模拟基线（非板端实测轨迹），我可以协助只读诊断或演示调度模式切换。',
  },
])

let rafId = null
let monitorTimer = null
let simTime = 0
let lastAlertSig = ''
let isUnmounted = false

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

function jitterY(val) {
  const clamped = Math.max(0, Math.min(5.2, Number(val) || 0))
  return 140 - (clamped / 5.2) * 122
}

const jitterStats = computed(() => {
  const sorted = [...jitterSamples.value].sort((a, b) => a - b)
  if (sorted.length === 0) return { p50: 0, p99: 0, max: 0 }
  const p50Idx = Math.min(sorted.length - 1, Math.max(0, Math.ceil(sorted.length * 0.5) - 1))
  const p99Idx = Math.min(sorted.length - 1, Math.max(0, Math.ceil(sorted.length * 0.99) - 1))
  const p50 = sorted[p50Idx] ?? 0
  const p99 = sorted[p99Idx] ?? 0
  const max = sorted[sorted.length - 1] ?? 0
  return { p50, p99, max }
})

const ipcNodes = computed(() => {
  const loDim = hiCrit.value || elasticScale.value > 1.05
  return [
    { id: 'stop', label: 'StopGuard', x: 90, y: 54, w: 112, h: 28, color: '#ff3b30', dim: false, hub: false },
    { id: 'sensor', label: 'SensorTask', x: 90, y: 106, w: 112, h: 28, color: '#007aff', dim: false, hub: false },
    { id: 'motion', label: 'MotionTask', x: 90, y: 158, w: 112, h: 28, color: '#ff9500', dim: false, hub: false },
    { id: 'kalman', label: 'KalmanTask', x: 90, y: 210, w: 112, h: 28, color: '#34c759', dim: false, hub: false },
    { id: 'uart', label: 'UartBridge', x: 90, y: 262, w: 112, h: 28, color: '#0a84ff', dim: false, hub: false },

    { id: 'sem', label: 'StopSem', x: 320, y: 66, w: 116, h: 26, color: '#ff3b30', dim: false, hub: true },
    { id: 'i2c', label: 'I2C Mutex', x: 320, y: 126, w: 116, h: 26, color: '#ff9500', dim: false, hub: true },
    { id: 'envq', label: 'EnvQueue', x: 320, y: 188, w: 116, h: 26, color: '#34c759', dim: false, hub: true },
    { id: 'ring', label: 'UartRingBuf', x: 320, y: 250, w: 116, h: 26, color: '#0a84ff', dim: false, hub: true },

    { id: 'recon', label: 'ReconTask', x: 546, y: 80, w: 112, h: 28, color: '#af52de', dim: false, hub: false },
    { id: 'oled', label: 'OledUiTask', x: 546, y: 138, w: 112, h: 28, color: '#5856d6', dim: loDim, hub: false },
    { id: 'mqtt', label: 'MqttTask', x: 546, y: 196, w: 112, h: 28, color: '#30b0c7', dim: loDim, hub: false },
    { id: 'log', label: 'LogTask', x: 546, y: 254, w: 112, h: 28, color: '#8e8e93', dim: loDim, hub: false },
  ]
})

const ipcLinks = computed(() => {
  const loDim = hiCrit.value || elasticScale.value > 1.05
  return [
    { id: 'l1', d: 'M146,54 C204,54 204,66 262,66', color: '#ff3b30', dur: '1.1s', dim: false },
    { id: 'l2', d: 'M146,106 C204,106 204,126 262,126', color: '#007aff', dur: '1.4s', dim: false },
    { id: 'l3', d: 'M146,158 C204,158 204,126 262,126', color: '#ff9500', dur: '1.7s', dim: false },
    { id: 'l4', d: 'M146,210 C204,210 204,188 262,188', color: '#34c759', dur: '1.5s', dim: false },
    { id: 'l5', d: 'M146,262 C204,262 204,250 262,250', color: '#0a84ff', dur: '1.3s', dim: false },

    { id: 'l6', d: 'M378,66 C434,66 434,80 490,80', color: '#af52de', dur: '2.0s', dim: false },
    { id: 'l7', d: 'M378,188 C434,188 434,138 490,138', color: '#5856d6', dur: '2.2s', dim: loDim },
    { id: 'l8', d: 'M378,188 C434,188 434,196 490,196', color: '#30b0c7', dur: '2.4s', dim: loDim },
    { id: 'l9', d: 'M378,250 C434,250 434,254 490,254', color: '#8e8e93', dur: '2.8s', dim: loDim },
  ]
})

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
  const isNegatedOrReadOnly = /不要|别|勿|只诊断|仅诊断|只看|检查一下/.test(q)

  if (!isNegatedOrReadOnly && /过载|模拟|压测|自动调度/.test(q)) {
    const prevJitter = jitterMs.value
    burstLoad.value = true
    hiCrit.value = true
    elasticScale.value = 1.6
    sensorQos.value = true
    jitterSamples.value = seedJitter(jitterMs.value)
    pushKernelEvent('HI-CRIT', '[SIM] Burst load injected; LO OledUi/Log/Mqtt dropped', 'warn')
    pushUtilSample()
    workbenchStore.showToast('[SIM] 已模拟过载并切换 HI-CRIT + 弹性降级')
    const jitterDesc =
      jitterMs.value < prevJitter
        ? `抖动压降至 ${jitterMs.value.toFixed(1)}ms`
        : `当前抖动 ${jitterMs.value.toFixed(1)}ms`
    return {
      toolCall: {
        name: 'switch_hi_crit',
        args: 'enabled=true, scale=1.6×',
        result: `[SIM 本地演示，未下发板端] U(t)=${utilizationPct.value}%，Miss=${missCount.value}`,
      },
      reply: `[SIM 本地演示，未下发板端] 已注入高显示负载并切换 EDF-VD 为 HI-CRIT 模式，OledUi / Log / Mqtt 弹性周期 1.6×，${jitterDesc}。`,
    }
  }

  if (!isNegatedOrReadOnly && /弹性|降级|保采集|节能/.test(q)) {
    const prevJitter = jitterMs.value
    elasticScale.value = 1.8
    sensorQos.value = true
    jitterSamples.value = seedJitter(jitterMs.value)
    pushKernelEvent('ELASTIC', '[SIM] LO period scaled to 1.8x; SensorTask VD tightened', 'info')
    pushUtilSample()
    workbenchStore.showToast('[SIM] 已执行 elastic_throttle(1.8×)')
    const jitterDesc =
      jitterMs.value < prevJitter
        ? `抖动降至 ${jitterMs.value.toFixed(1)}ms`
        : `当前抖动 ${jitterMs.value.toFixed(1)}ms`
    return {
      toolCall: {
        name: 'elastic_throttle',
        args: 'scale=1.8×, boost_qos=true',
        result: `[SIM 本地演示，未下发板端] U(t)=${utilizationPct.value}%，${jitterDesc}`,
      },
      reply: `[SIM 本地演示，未下发板端] 已对低关键度线程应用 1.8× 弹性周期缩放，${jitterDesc}。`,
    }
  }

  if (!isNegatedOrReadOnly && /恢复|默认|复位|常规|lo/.test(q)) {
    burstLoad.value = false
    hiCrit.value = false
    elasticScale.value = 1.0
    sensorQos.value = false
    jitterSamples.value = seedJitter(jitterMs.value)
    pushKernelEvent('RESET', '[SIM] Restored LO-CRIT nominal schedule (9 threads)', 'ok')
    pushUtilSample()
    workbenchStore.showToast('[SIM] 已恢复默认 LO-CRIT 调度')
    return {
      toolCall: {
        name: 'reset_scheduler',
        args: 'mode="LO-CRIT"',
        result: `[SIM 本地演示，未下发板端] U(t)=${utilizationPct.value}%`,
      },
      reply: `[SIM 本地演示，未下发板端] 已复位至默认 LO-CRIT 模式，当前模拟利用率 ${utilizationPct.value}%，空闲堆 ${heapFreeKb.value} KB。`,
    }
  }

  return {
    toolCall: {
      name: 'inspect_tasks',
      args: 'window="600ms", readonly=true',
      result: `[SIM 只读诊断] Miss=${missCount.value}, U(t)=${utilizationPct.value}%, MaxStack=${maxStackPct.value}%`,
    },
    reply: `[SIM 只读诊断] 当前为 ${hiCrit.value ? 'HI-CRIT' : 'LO-CRIT'} 演示模式，模拟 CPU 利用率 ${utilizationPct.value}%，抖动 ${jitterMs.value.toFixed(1)}ms，空闲堆 ${heapFreeKb.value} KB，栈高水位峰值 ${maxStackPct.value}%${maxStackPct.value >= (Number(workbenchStore.settings.stackWarnPct) || 75) ? '（已逼近告警线，可考虑执行弹性降级）' : '（处于安全裕度内）'}。`,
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
    if (isUnmounted) return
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
    if (isUnmounted) return
    aiOnline.value = false
    const res = executeLocalTool(prompt)
    chatMessages.value.push({
      id: nextMsgId++,
      role: 'assistant',
      toolCall: res.toolCall,
      text: res.reply,
    })
  } finally {
    if (!isUnmounted) {
      aiLoading.value = false
      await scrollChatToBottom()
    }
  }
}

function onSenderSubmit(val) {
  const text = typeof val === 'string' && val.trim() ? val : chatInput.value
  chatInput.value = ''
  sendAgentPrompt(text)
}

function checkKernelProactiveAlert() {
  pushUtilSample()
  const cpuWarn = Number(workbenchStore.settings.cpuWarnPct) || 82
  const stackWarn = Number(workbenchStore.settings.stackWarnPct) || 75
  const sig = `${utilizationPct.value >= cpuWarn}-${maxStackPct.value >= stackWarn}-${missCount.value > 0}`
  if (sig === 'false-false-false') {
    lastAlertSig = ''
    return
  }
  if (sig === lastAlertSig) return
  lastAlertSig = sig

  const msg = `[SIM 演示告警] 模拟内核压力升高：U(t)=${utilizationPct.value}%，最大栈水位 ${maxStackPct.value}%，Miss=${missCount.value}。`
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
    jitterSamples.value = seedJitter(jitterMs.value)
    pushKernelEvent('STOP_GUARD', '[SIM] Local STOP signal received; HI-CRIT preview engaged', 'warn')
    pushUtilSample()
    chatMessages.value.push({
      id: nextMsgId++,
      role: 'assistant',
      proactive: true,
      toolCall: {
        name: 'switch_hi_crit',
        args: 'trigger="STOP_GUARD"',
        result: '[SIM 演示] 已切换本地 HI-CRIT 保护态（未测量真实硬件抢占耗时）',
      },
      text: '[SIM 演示] 已收到本地 STOP 信号，模拟切换至 HI-CRIT 保护态（未测量真实硬件抢占耗时）。',
    })
    scrollChatToBottom()
  },
)

function onGanttMove(ev) {
  const wrap = ganttWrapRef.value
  if (!wrap) return
  const rect = wrap.getBoundingClientRect()
  const y = ev.clientY - rect.top
  const headerH = 42
  if (y < headerH) {
    hoveredRow.value = null
    return
  }
  const rowH = (rect.height - headerH) / threadViews.value.length
  const idx = Math.floor((y - headerH) / rowH)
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
  const rulerH = 20
  const cpuH = 22
  const headerH = rulerH + cpuH
  const plotW = w - labelW - 14
  const rowH = (h - headerH) / threadViews.value.length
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

  // Item 1a: Hi3861 CPU0 single-core aggregated strip
  ctx.fillStyle = isDark ? 'rgba(0,122,255,0.08)' : 'rgba(0,122,255,0.05)'
  ctx.fillRect(0, rulerH, w, cpuH)
  ctx.font = '600 10px "MiSans", -apple-system, sans-serif'
  ctx.fillStyle = isDark ? '#7dd3fc' : '#0056b3'
  ctx.textAlign = 'left'
  ctx.fillText('CPU0 单核', 10, rulerH + cpuH / 2 + 0.5)
  ctx.fillStyle = isDark ? 'rgba(255,255,255,0.08)' : 'rgba(15,23,42,0.08)'
  ctx.fillRect(labelW, rulerH + 4, plotW, cpuH - 8)

  const sensorEnds = []
  const kalmanStarts = []
  const kalmanEnds = []
  const uartStarts = []

  // Rows + capsules + Ready lead-in + VD flags
  threadViews.value.forEach((th, idx) => {
    const y = headerH + idx * rowH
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
        // Ready queue lead-in sliver
        const readyW = Math.min(6, Math.max(0, drawX - labelW))
        if (readyW >= 2) {
          ctx.fillStyle = `${th.color}44`
          ctx.fillRect(drawX - readyW, cy + 2, readyW, ch - 4)
        }

        // Running capsule
        const grad = ctx.createLinearGradient(drawX, cy, drawX, cy + ch)
        grad.addColorStop(0, th.color)
        grad.addColorStop(1, `${th.color}cc`)
        ctx.fillStyle = grad
        ctx.beginPath()
        ctx.roundRect(drawX, cy, drawW, ch, 5)
        ctx.fill()

        // Project onto CPU0 aggregated strip
        ctx.fillStyle = th.color
        ctx.fillRect(drawX, rulerH + 4, drawW, cpuH - 8)

        // EDF-VD virtual deadline flag for HI threads
        if (isHi && x2 + 12 < w - 14) {
          const vdX = Math.min(w - 15, x2 + 10)
          ctx.strokeStyle = `${th.color}aa`
          ctx.lineWidth = 1
          ctx.beginPath()
          ctx.moveTo(vdX, cy)
          ctx.lineTo(vdX, cy + ch)
          ctx.stroke()
          ctx.fillStyle = th.color
          ctx.beginPath()
          ctx.moveTo(vdX, cy)
          ctx.lineTo(vdX + 4, cy + 2.5)
          ctx.lineTo(vdX, cy + 5)
          ctx.closePath()
          ctx.fill()
        }

        if (th.name === 'SensorTask') sensorEnds.push({ x: Math.min(w - 14, x2), y: cy + ch / 2 })
        if (th.name === 'KalmanTask') {
          kalmanStarts.push({ x: drawX, y: cy + ch / 2 })
          kalmanEnds.push({ x: Math.min(w - 14, x2), y: cy + ch / 2 })
        }
        if (th.name === 'UartBridge') uartStarts.push({ x: drawX, y: cy + ch / 2 })
      }
    }
  })

  // Perfetto causal flow Bezier lines
  ctx.save()
  ctx.strokeStyle = isDark ? 'rgba(56,189,248,0.45)' : 'rgba(0,122,255,0.34)'
  ctx.lineWidth = 1.1
  sensorEnds.forEach((se) => {
    const target = kalmanStarts.find((ks) => ks.x > se.x && ks.x - se.x < 120)
    if (target) {
      const mx = (se.x + target.x) / 2
      ctx.beginPath()
      ctx.moveTo(se.x, se.y)
      ctx.bezierCurveTo(mx, se.y, mx, target.y, target.x, target.y)
      ctx.stroke()
    }
  })
  kalmanEnds.forEach((ke) => {
    const target = uartStarts.find((us) => us.x > ke.x && us.x - ke.x < 120)
    if (target) {
      const mx = (ke.x + target.x) / 2
      ctx.beginPath()
      ctx.moveTo(ke.x, ke.y)
      ctx.bezierCurveTo(mx, ke.y, mx, target.y, target.x, target.y)
      ctx.stroke()
    }
  })
  ctx.restore()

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
    ctx.fillRect(labelW, headerH, plotW, h - headerH)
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

let osClockTimer = null

onMounted(() => {
  rafId = requestAnimationFrame(loop)
  osClockTimer = setInterval(() => {
    nowOsTickMs.value = Date.now()
  }, 1000)
  monitorTimer = setInterval(() => {
    checkKernelProactiveAlert()
  }, 10000)
})

onBeforeUnmount(() => {
  isUnmounted = true
  if (rafId !== null) {
    cancelAnimationFrame(rafId)
    rafId = null
  }
  if (osClockTimer) {
    clearInterval(osClockTimer)
    osClockTimer = null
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
  align-items: stretch;
}

.diag-sidebar {
  display: flex;
  flex-direction: column;
  gap: 14px;
  min-height: 0;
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
  height: 316px;
  border-radius: 14px;
  border: 1px solid var(--border);
  overflow: hidden;
  background: var(--surface-muted);
}

.mini-seg {
  display: inline-flex;
  align-items: center;
  gap: 2px;
  padding: 2px;
  border-radius: 999px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
}

.mini-seg-btn {
  border: none;
  background: transparent;
  color: var(--muted);
  font-size: 0.68rem;
  font-weight: 600;
  padding: 3px 9px;
  border-radius: 999px;
  cursor: pointer;
  transition: all 150ms ease;
}

.mini-seg-btn.is-active {
  background: var(--surface);
  color: var(--ink);
  box-shadow: 0 1px 4px rgba(15, 23, 42, 0.12);
}

.ipc-wrap {
  width: 100%;
  height: 316px;
  border-radius: 14px;
  border: 1px solid var(--border);
  overflow: hidden;
  background: var(--surface-muted);
}

.ipc-svg {
  width: 100%;
  height: 100%;
  display: block;
}

.ipc-col-lbl {
  font-family: var(--font-sans);
  font-size: 10px;
  font-weight: 600;
  fill: var(--muted);
}

.ipc-node-bg {
  fill: var(--surface);
}

.ipc-node-txt {
  font-family: var(--font-sans);
  font-size: 10.5px;
  font-weight: 600;
  fill: var(--ink);
}

.is-dim {
  opacity: 0.42;
}

.kernel-log {
  display: flex;
  flex-direction: column;
  gap: 3px;
  padding: 7px 10px;
  border-radius: 10px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
  font-family: var(--font-mono);
  font-size: 0.66rem;
}

.kl-row {
  display: flex;
  align-items: center;
  gap: 7px;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}

.kl-ts {
  color: var(--muted);
  flex-shrink: 0;
}

.kl-tag {
  padding: 0 5px;
  border-radius: 4px;
  font-weight: 700;
  font-size: 0.62rem;
  flex-shrink: 0;
}
.kl-tag--ok { background: var(--success-soft); color: var(--success); }
.kl-tag--info { background: var(--accent-soft); color: var(--ios-blue); }
.kl-tag--warn { background: var(--warning-soft); color: var(--warning); }

.kl-msg {
  color: var(--ink-soft);
  overflow: hidden;
  text-overflow: ellipsis;
}

.jitter-view {
  display: flex;
  flex-direction: column;
  gap: 8px;
}

.jitter-svg {
  width: 100%;
  height: 156px;
  display: block;
}

.j-lbl {
  font-family: var(--font-sans);
  font-size: 8.5px;
  fill: var(--muted);
}
.j-lbl--red { fill: var(--ios-red); font-weight: 600; }
.j-lbl--orange { fill: var(--ios-orange); font-weight: 600; }
.j-lbl--blue { fill: var(--ios-blue); font-weight: 600; }

.jitter-pills {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}

.jp {
  padding: 2px 8px;
  border-radius: 999px;
  font-size: 0.68rem;
  color: var(--muted);
  background: var(--surface-muted);
  border: 1px solid var(--border);
}
.jp strong {
  color: var(--ink);
  margin-left: 2px;
}
.jp--ok strong {
  color: var(--success);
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
  flex: 1;
  min-height: 0;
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
  flex: 1;
  min-height: 210px;
  max-height: 360px;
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

/* ===== Device Connection Status Card ===== */
.device-link-card {
  padding: 14px;
  display: flex;
  flex-direction: column;
  gap: 9px;
}

.dev-list {
  display: flex;
  flex-direction: column;
  gap: 7px;
}

.dev-row {
  display: grid;
  grid-template-columns: 8px 1fr auto;
  align-items: center;
  gap: 9px;
  padding: 7px 9px;
  border-radius: 10px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
}

.dev-dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
}
.dev-dot.is-ok {
  background: var(--ios-green);
  box-shadow: 0 0 0 3px rgba(52, 199, 89, 0.16);
}
.dev-dot.is-sim {
  background: var(--ios-orange);
  box-shadow: 0 0 0 3px rgba(255, 149, 0, 0.18);
}

.dev-meta {
  display: flex;
  flex-direction: column;
  line-height: 1.25;
  min-width: 0;
}

.dev-name {
  font-size: 0.74rem;
  font-weight: 600;
  color: var(--ink);
}

.dev-sub {
  font-size: 0.66rem;
  color: var(--muted);
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}

.dev-badge {
  padding: 2px 7px;
  border-radius: 999px;
  font-size: 0.64rem;
  font-weight: 600;
  flex-shrink: 0;
}
.dev-badge.is-ok {
  color: var(--success);
  background: var(--success-soft);
}
.dev-badge.is-sim {
  color: var(--warning);
  background: var(--warning-soft);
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
