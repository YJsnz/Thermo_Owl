<template>
  <div class="environment-page">
    <section class="page-heading">
      <div>
        <p class="eyebrow">ENVIRONMENT · SIMULATION</p>
        <h1>环境曲线</h1>
        <p class="subtitle">
          用本地模拟的 env v1 消息观察空气温度、相对湿度和照度。缺测保留断点，
          0°C 正常绘制。
        </p>
      </div>
      <span class="sim-chip">
        <span class="sim-dot" aria-hidden="true"></span>
        本地模拟数据
      </span>
    </section>

    <div class="session-bar" aria-label="当前模拟会话">
      <span>
        设备 <strong>{{ history.device ?? '等待模拟数据' }}</strong>
      </span>
      <span>
        启动会话 <strong>{{ history.bootId ?? '—' }}</strong>
      </span>
      <span>
        最近样本 <strong>{{ lastUpdateLabel }}</strong>
      </span>
    </div>

    <section class="metric-grid" aria-label="最新环境读数">
      <button
        v-for="kind in ENV_KIND_ORDER"
        :key="kind"
        type="button"
        class="metric-card"
        :class="{ active: selectedKind === kind }"
        :style="{ '--metric-color': ENV_KIND_META[kind].color }"
        :aria-pressed="selectedKind === kind"
        @click="selectedKind = kind"
      >
        <span class="metric-label">{{ ENV_KIND_META[kind].label }}</span>
        <span class="metric-value">
          <template
            v-if="
              readings[kind].state === 'valid' ||
              readings[kind].state === 'stale'
            "
          >
            {{ formatReading(kind, readings[kind].rawValue) }}
            <small>{{ ENV_KIND_META[kind].unitLabel }}</small>
          </template>
          <template v-else>—</template>
        </span>
        <span class="metric-meta">
          <span class="metric-state" :class="readings[kind].state">
            {{ stateLabel(readings[kind].state) }}
          </span>
          <span>
            {{
              readings[kind].t_mono_ms === null
                ? '等待样本'
                : `启动后 ${formatMonotonic(readings[kind].t_mono_ms)}`
            }}
          </span>
        </span>
      </button>
    </section>

    <section
      class="panel chart-panel"
      :style="{ '--metric-color': currentMeta.color }"
    >
      <div class="panel-head">
        <div>
          <h2>{{ currentMeta.label }}曲线</h2>
          <p class="panel-subtitle">
            横轴是启动后的单调时间；缺测处断线，过期点用空心圆标出。
          </p>
        </div>
        <div class="chart-controls" role="group" aria-label="时间窗">
          <span class="controls-label">时间窗</span>
          <button
            v-for="option in WINDOW_OPTIONS"
            :key="option.ms"
            type="button"
            class="window-button"
            :aria-pressed="windowMs === option.ms"
            @click="windowMs = option.ms"
          >
            {{ option.label }}
          </button>
        </div>
      </div>

      <div class="chart-legend" aria-label="曲线图例">
        <span class="legend-item">
          <i class="legend-line"></i>
          有效值
        </span>
        <span class="legend-item">
          <i class="legend-point"></i>
          孤立有效点
        </span>
        <span class="legend-item">
          <i class="legend-stale"></i>
          过期 STALE（最近有效值）
        </span>
        <span class="legend-item">
          <i class="legend-gap"></i>
          缺测 INVALID（断线）
        </span>
      </div>

      <EnvironmentChart :series="series" />
    </section>

    <section class="panel events-panel">
      <div class="panel-head">
        <div>
          <h2>最近质量事件</h2>
          <p class="panel-subtitle">
            flags 含 INVALID 的样本记作缺测事件，不会画成 0°C 或其他假读数。
          </p>
        </div>
        <span class="event-count">
          {{ events.length ? `最近 ${events.length} 条` : '暂无' }}
        </span>
      </div>

      <ul v-if="events.length" class="event-list">
        <li v-for="event in events" :key="event.key" class="event-row">
          <span class="event-time">{{ formatMonotonic(event.t_mono_ms) }}</span>
          <span class="event-kind">{{ ENV_KIND_META[event.kind].label }}</span>
          <span class="event-status" :class="event.status">
            {{ event.statusLabel }}
          </span>
        </li>
      </ul>
      <p v-else class="empty-note">当前还没有质量事件。</p>
    </section>

    <p class="mock-note">
      演示说明：页面启动时预填最近 15 分钟的确定性模拟 env 样本，并按 1
      秒节拍继续追加（温度/湿度每 3 秒，照度每 1 秒）；模拟消息包含 INVALID
      与 STALE。它不代表真实环境读数。后续接入 FastAPI / MQTT 时，只需要替换
      数据源，页面字段与 flags 语义保持不变。当前提供 5 分钟、30 分钟和 2
      小时时间窗；24 小时时间窗将在接入服务端历史后提供。
    </p>
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, ref, shallowRef } from 'vue'
import EnvironmentChart from './EnvironmentChart.vue'
import {
  createMockEnvironmentStream,
  DEFAULT_PREFILL_MS,
  MOCK_TICK_MS,
} from '../../api/mockEnvironment.js'
import {
  appendEnvironmentMessages,
  createEnvironmentHistory,
} from './environmentHistory.js'
import {
  buildEnvironmentSeries,
  collectQualityEvents,
  ENV_KIND_META,
  ENV_KIND_ORDER,
  formatMonotonic,
  formatReading,
  summarizeLatestByKind,
} from './environmentSeries.js'

const WINDOW_OPTIONS = [
  { label: '5 分钟', ms: 5 * 60 * 1000 },
  { label: '30 分钟', ms: 30 * 60 * 1000 },
  { label: '2 小时', ms: 2 * 60 * 60 * 1000 },
]

const selectedKind = ref('air_temperature')
const windowMs = ref(WINDOW_OPTIONS[0].ms)
const history = shallowRef(createEnvironmentHistory())

const readings = computed(() => summarizeLatestByKind(history.value.messages))
const currentMeta = computed(() => ENV_KIND_META[selectedKind.value])
const series = computed(() =>
  buildEnvironmentSeries(
    history.value.messages,
    selectedKind.value,
    windowMs.value,
  ),
)
const events = computed(() => collectQualityEvents(history.value.messages, 6))
const lastUpdateLabel = computed(() => {
  const messages = history.value.messages
  if (messages.length === 0) {
    return '—'
  }
  return `启动后 ${formatMonotonic(messages[messages.length - 1].t_mono_ms)}`
})

let stream = null
let unsubscribe = null

function ingest(messages) {
  if (!messages || messages.length === 0) {
    return
  }
  history.value = appendEnvironmentMessages(history.value, messages)
}

function stateLabel(state) {
  return {
    empty: '等待数据',
    valid: '有效',
    invalid: '缺测',
    stale: '过期',
  }[state]
}

onMounted(() => {
  stream = createMockEnvironmentStream({
    prefillMs: DEFAULT_PREFILL_MS,
    tickMs: MOCK_TICK_MS,
  })
  ingest(stream.initialMessages)
  unsubscribe = stream.subscribe(ingest)
  stream.start()
})

onBeforeUnmount(() => {
  unsubscribe?.()
  stream?.stop()
})
</script>

<style scoped>
.environment-page {
  display: flex;
  flex-direction: column;
  gap: 18px;
}

.page-heading {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  gap: 20px;
  padding: 10px 2px 4px;
}

.eyebrow {
  margin: 0 0 8px;
  color: var(--accent);
  font-size: 0.7rem;
  font-weight: 750;
  letter-spacing: 0.13em;
}

h1 {
  margin: 0;
  font-size: clamp(1.8rem, 3.2vw, 2.5rem);
  line-height: 1.1;
  letter-spacing: -0.03em;
}

.subtitle {
  max-width: 70ch;
  margin: 10px 0 0;
  color: var(--muted);
  font-size: 0.93rem;
  line-height: 1.65;
}

.sim-chip {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  flex: 0 0 auto;
  padding: 7px 12px;
  border: 1px solid var(--border);
  border-radius: 999px;
  background: var(--surface);
  color: var(--muted);
  font-size: 0.78rem;
  font-weight: 650;
  white-space: nowrap;
  box-shadow: 0 4px 14px rgba(35, 58, 99, 0.05);
}

.sim-dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: #21a366;
  box-shadow: 0 0 0 3px rgba(33, 163, 102, 0.12);
}

.session-bar {
  display: flex;
  flex-wrap: wrap;
  gap: 10px 28px;
  padding: 11px 15px;
  border: 1px solid var(--border);
  border-radius: 14px;
  background: rgba(255, 255, 255, 0.65);
  color: var(--muted);
  font-size: 0.78rem;
}

.session-bar strong {
  color: var(--ink);
  font-weight: 650;
  font-variant-numeric: tabular-nums;
}

.metric-grid {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 14px;
}

.metric-card {
  position: relative;
  display: flex;
  flex-direction: column;
  align-items: stretch;
  gap: 8px;
  min-width: 0;
  padding: 18px 18px 14px;
  overflow: hidden;
  text-align: left;
  color: inherit;
  background: var(--surface);
  border: 1px solid var(--border);
  border-radius: 16px;
  box-shadow: 0 8px 22px rgba(35, 58, 99, 0.045);
  cursor: pointer;
  transition:
    transform 160ms ease,
    box-shadow 160ms ease,
    border-color 160ms ease;
}

.metric-card::before {
  position: absolute;
  inset: 0 0 auto 0;
  height: 3px;
  background: var(--metric-color);
  content: "";
}

.metric-card:hover {
  transform: translateY(-1px);
  box-shadow: 0 12px 26px rgba(35, 58, 99, 0.08);
}

.metric-card:focus-visible {
  outline: 2px solid var(--accent);
  outline-offset: 2px;
}

.metric-card.active {
  border-color: var(--accent);
  box-shadow:
    0 0 0 3px var(--accent-soft),
    0 12px 26px rgba(35, 58, 99, 0.08);
}

.metric-label {
  color: var(--muted);
  font-size: 0.8rem;
  font-weight: 700;
}

.metric-value {
  display: flex;
  align-items: baseline;
  gap: 6px;
  min-height: 2.2rem;
  color: var(--ink);
  font-size: clamp(1.55rem, 2.6vw, 2.05rem);
  font-variant-numeric: tabular-nums;
  font-weight: 760;
  letter-spacing: -0.02em;
  line-height: 1.05;
}

.metric-value small {
  color: var(--muted);
  font-size: 0.82rem;
  font-weight: 650;
  letter-spacing: 0;
}

.metric-meta {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  color: var(--muted);
  font-size: 0.72rem;
}

.metric-state,
.event-status {
  display: inline-flex;
  align-items: center;
  width: max-content;
  padding: 2px 8px;
  border-radius: 999px;
  font-size: 0.7rem;
  font-weight: 700;
  line-height: 1.5;
}

.metric-state.valid {
  color: var(--success);
  background: #e8f6ee;
}

.metric-state.stale {
  color: var(--warning);
  background: #fff3dc;
}

.metric-state.invalid,
.event-status.invalid {
  color: var(--danger);
  background: #fdeceb;
}

.metric-state.empty {
  color: var(--muted);
  background: var(--surface-muted);
}

.event-status.stale {
  color: var(--warning);
  background: #fff3dc;
}

.panel {
  padding: 18px 20px 20px;
  background: var(--surface);
  border: 1px solid var(--border);
  border-radius: 18px;
  box-shadow: var(--shadow);
}

.panel-head {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 14px 24px;
  margin-bottom: 12px;
}

h2 {
  margin: 0;
  color: var(--ink);
  font-size: 1.05rem;
  letter-spacing: -0.01em;
}

.panel-subtitle {
  margin: 5px 0 0;
  color: var(--muted);
  font-size: 0.8rem;
  line-height: 1.55;
}

.chart-controls {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 7px;
}

.controls-label {
  margin-right: 2px;
  color: var(--muted);
  font-size: 0.75rem;
}

.window-button {
  padding: 6px 11px;
  background: var(--surface);
  border: 1px solid var(--border);
  border-radius: 999px;
  color: var(--muted);
  font-size: 0.75rem;
  font-weight: 650;
  cursor: pointer;
  transition:
    background-color 160ms ease,
    border-color 160ms ease,
    color 160ms ease;
}

.window-button:hover {
  color: var(--accent);
  border-color: #bcd0f5;
}

.window-button[aria-pressed="true"] {
  color: var(--accent);
  background: var(--accent-soft);
  border-color: #bcd0f5;
}

.window-button:focus-visible {
  outline: 2px solid var(--accent);
  outline-offset: 1px;
}

.chart-legend {
  display: flex;
  flex-wrap: wrap;
  gap: 8px 16px;
  margin: 2px 0 6px;
  color: var(--muted);
  font-size: 0.74rem;
}

.legend-item {
  display: inline-flex;
  align-items: center;
  gap: 6px;
}

.legend-line {
  display: inline-block;
  width: 20px;
  border-top: 2px solid var(--metric-color);
}

.legend-point {
  display: inline-block;
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: var(--metric-color);
}

.legend-stale {
  display: inline-block;
  width: 9px;
  height: 9px;
  border: 2px solid var(--metric-color);
  border-radius: 50%;
  background: var(--surface);
}

.legend-gap {
  display: inline-block;
  width: 20px;
  border-top: 2px dashed #a8b7ca;
}

.events-panel {
  padding-bottom: 16px;
}

.event-count {
  padding: 5px 10px;
  border-radius: 999px;
  background: var(--surface-muted);
  color: var(--muted);
  font-size: 0.72rem;
  font-weight: 650;
  white-space: nowrap;
}

.event-list {
  display: flex;
  flex-direction: column;
  gap: 0;
  margin: 2px 0 0;
  padding: 0;
  list-style: none;
}

.event-row {
  display: grid;
  grid-template-columns: 64px minmax(0, 1fr) auto;
  align-items: center;
  gap: 12px;
  padding: 11px 2px;
  border-top: 1px solid var(--border);
  font-size: 0.8rem;
}

.event-row:first-child {
  border-top: 0;
}

.event-time {
  color: var(--muted);
  font-variant-numeric: tabular-nums;
}

.event-kind {
  color: var(--ink);
  font-weight: 650;
}

.empty-note,
.mock-note {
  color: var(--muted);
  font-size: 0.8rem;
  line-height: 1.6;
}

.empty-note {
  margin: 4px 0 0;
}

.mock-note {
  margin: 0;
  padding: 12px 14px;
  background: rgba(255, 255, 255, 0.55);
  border: 1px dashed var(--border);
  border-radius: 12px;
}

@media (max-width: 860px) {
  .metric-grid {
    grid-template-columns: 1fr;
  }

  .page-heading {
    flex-direction: column;
  }

  .panel {
    padding: 16px;
  }
}

@media (max-width: 520px) {
  .event-row {
    grid-template-columns: 52px minmax(0, 1fr) auto;
    gap: 8px;
  }

  .session-bar {
    gap: 8px 16px;
  }
}
</style>
