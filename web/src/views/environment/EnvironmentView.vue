<template>
  <div class="environment-page">
    <section class="page-heading">
      <div class="heading-copy">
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
      <span class="session-live">
        <span class="session-pulse" aria-hidden="true"></span>
        模拟会话运行中
      </span>
      <span class="session-field">
        <span class="session-label">设备</span>
        <strong>{{ history.device ?? '等待模拟数据' }}</strong>
      </span>
      <span class="session-field">
        <span class="session-label">启动会话</span>
        <strong>{{ history.bootId ?? '—' }}</strong>
      </span>
      <span class="session-field session-field-last">
        <span class="session-label">最近样本</span>
        <strong>{{ lastUpdateLabel }}</strong>
      </span>
    </div>

    <section class="metric-grid" aria-label="最新环境读数">
      <button
        v-for="kind in ENV_KIND_ORDER"
        :key="kind"
        type="button"
        class="metric-card"
        :class="{ active: selectedKind === kind }"
        :style="{
          '--metric-color': ENV_KIND_META[kind].color,
          '--metric-soft': ENV_KIND_META[kind].softColor,
        }"
        :aria-pressed="selectedKind === kind"
        @click="selectedKind = kind"
      >
        <span class="metric-top">
          <span class="metric-icon" aria-hidden="true">
            <MetricIcon :kind="kind" />
          </span>
          <span class="metric-label">{{ ENV_KIND_META[kind].label }}</span>
        </span>
        <span class="metric-main">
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
          <span class="metric-spark" aria-hidden="true">
            <MetricSparkline
              :line-data="seriesByKind[kind].lineData"
              :window-start="seriesByKind[kind].windowStart"
              :window-end="seriesByKind[kind].windowEnd"
            />
          </span>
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
      :style="{
        '--metric-color': currentMeta.color,
        '--metric-soft': currentMeta.softColor,
      }"
    >
      <div class="panel-head">
        <div class="panel-title">
          <span class="panel-icon" aria-hidden="true">
            <MetricIcon :kind="selectedKind" />
          </span>
          <div>
            <h2>{{ currentMeta.label }}曲线</h2>
            <p class="panel-subtitle">
              横轴是启动后的单调时间；缺测处断线，过期点用空心圆标出。
            </p>
          </div>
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
        <li
          v-for="event in events"
          :key="event.key"
          class="event-row"
          :class="event.status"
        >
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
      <span class="mock-note-tag">SIM</span>
      <span>
        演示说明：页面启动时预填最近 15 分钟的确定性模拟 env 样本，并按 1
        秒节拍继续追加（温度/湿度每 3 秒，照度每 1 秒）；模拟消息包含 INVALID
        与 STALE。它不代表真实环境读数。后续接入 FastAPI / MQTT 时，只需要替换
        数据源，页面字段与 flags 语义保持不变。当前提供 5 分钟、30 分钟和 2
        小时时间窗；24 小时时间窗将在接入服务端历史后提供。
      </span>
    </p>
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, ref, shallowRef } from 'vue'
import EnvironmentChart from './EnvironmentChart.vue'
import MetricIcon from './MetricIcon.vue'
import MetricSparkline from './MetricSparkline.vue'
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
const seriesByKind = computed(() =>
  Object.fromEntries(
    ENV_KIND_ORDER.map((kind) => [
      kind,
      buildEnvironmentSeries(history.value.messages, kind, windowMs.value),
    ]),
  ),
)
const series = computed(() => seriesByKind.value[selectedKind.value])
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
  gap: 24px;
  padding: 7px 2px 4px;
}

.heading-copy {
  min-width: 0;
  max-width: 760px;
}

.eyebrow {
  display: flex;
  align-items: center;
  gap: 10px;
  margin: 0 0 10px;
  color: var(--ember);
  font-family: var(--font-mono);
  font-size: 0.69rem;
  font-weight: 700;
  letter-spacing: 0.13em;
}

.eyebrow::before {
  width: 22px;
  height: 1px;
  background: var(--ember);
  content: "";
}

h1 {
  margin: 0;
  color: var(--brand);
  font-family: var(--font-display);
  font-size: clamp(2rem, 3.1vw, 2.7rem);
  font-weight: 700;
  line-height: 1.02;
  letter-spacing: -0.025em;
}

.subtitle {
  max-width: 88ch;
  margin: 12px 0 0;
  color: var(--muted);
  font-size: 0.9rem;
  line-height: 1.7;
  text-wrap: pretty;
}

.sim-chip {
  display: inline-flex;
  align-items: center;
  flex: 0 0 auto;
  gap: 8px;
  margin-top: 4px;
  padding: 7px 12px;
  border: 1px solid rgba(11, 29, 51, 0.1);
  border-radius: 999px;
  background: rgba(255, 253, 248, 0.82);
  color: var(--ink-soft);
  font-size: 0.74rem;
  font-weight: 700;
  letter-spacing: 0.04em;
  white-space: nowrap;
  box-shadow: 0 4px 14px rgba(22, 40, 66, 0.05);
}

.sim-dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: var(--ember);
  animation: sim-pulse 2.5s ease-in-out infinite;
}

@keyframes sim-pulse {
  0%,
  100% {
    box-shadow: 0 0 0 3px rgba(213, 97, 46, 0.12);
  }

  50% {
    box-shadow: 0 0 0 5px rgba(213, 97, 46, 0.035);
  }
}

.session-bar {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 10px 0;
  padding: 12px 16px;
  border: 1px solid rgba(11, 29, 51, 0.14);
  border-radius: 14px;
  color: rgba(255, 255, 255, 0.92);
  background: linear-gradient(135deg, #0b1d33 0%, #173b5b 100%);
  box-shadow: 0 12px 26px rgba(11, 29, 51, 0.16);
}

.session-live {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  flex: 0 0 auto;
  margin-right: 18px;
  padding-right: 18px;
  border-right: 1px solid rgba(255, 255, 255, 0.15);
  color: #f6e8da;
  font-size: 0.72rem;
  font-weight: 650;
  letter-spacing: 0.02em;
  white-space: nowrap;
}

.session-pulse {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: var(--ember);
  animation: sim-pulse 2.5s ease-in-out infinite;
}

.session-field {
  display: inline-flex;
  align-items: baseline;
  flex: 0 0 auto;
  gap: 8px;
  margin-right: 18px;
  padding-right: 18px;
  border-right: 1px solid rgba(255, 255, 255, 0.12);
  white-space: nowrap;
}

.session-field-last {
  margin-right: 0;
  padding-right: 0;
  border-right: 0;
}

.session-label {
  color: rgba(255, 255, 255, 0.55);
  font-size: 0.7rem;
  letter-spacing: 0.06em;
}

.session-bar strong {
  color: #ffffff;
  font-family: var(--font-mono);
  font-size: 0.76rem;
  font-weight: 600;
  letter-spacing: -0.01em;
  overflow-wrap: anywhere;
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
  gap: 14px;
  min-width: 0;
  padding: 16px 18px 14px;
  overflow: hidden;
  color: inherit;
  text-align: left;
  background:
    radial-gradient(circle at 96% 0%, var(--metric-soft), transparent 52%),
    var(--surface);
  border: 1px solid var(--border);
  border-radius: 16px;
  box-shadow: var(--shadow-soft);
  cursor: pointer;
  transition:
    transform 180ms ease,
    box-shadow 180ms ease,
    border-color 180ms ease;
}

.metric-card::before {
  position: absolute;
  inset: 0 0 auto 0;
  height: 3px;
  background: linear-gradient(90deg, var(--metric-color), transparent);
  content: "";
  opacity: 0.85;
}

.metric-card:hover {
  transform: translateY(-2px);
  box-shadow: 0 16px 32px rgba(22, 40, 66, 0.1);
}

.metric-card:focus-visible {
  outline: 2px solid var(--brand);
  outline-offset: 2px;
}

.metric-card.active {
  border-color: var(--metric-color);
  box-shadow:
    0 0 0 3px var(--metric-soft),
    0 14px 30px rgba(22, 40, 66, 0.09);
}

.metric-top {
  display: flex;
  align-items: center;
  gap: 10px;
  min-width: 0;
}

.metric-icon {
  display: grid;
  flex: 0 0 auto;
  place-items: center;
  width: 36px;
  height: 36px;
  padding: 8px;
  color: var(--metric-color);
  background: var(--metric-soft);
  border: 1px solid rgba(11, 29, 51, 0.06);
  border-radius: 11px;
  transition:
    color 180ms ease,
    background-color 180ms ease;
}

.metric-card.active .metric-icon {
  color: #ffffff;
  background: var(--metric-color);
}

.metric-label {
  color: var(--ink-soft);
  font-size: 0.84rem;
  font-weight: 700;
  letter-spacing: 0.01em;
}

.metric-main {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  min-width: 0;
}

.metric-value {
  display: flex;
  align-items: baseline;
  gap: 6px;
  min-width: 0;
  color: var(--brand);
  font-family: var(--font-display);
  font-size: clamp(1.9rem, 2.6vw, 2.45rem);
  font-variant-numeric: tabular-nums;
  font-weight: 700;
  letter-spacing: -0.02em;
  line-height: 1;
  white-space: nowrap;
}

.metric-value small {
  color: var(--muted);
  font-family: var(--font-sans);
  font-size: 0.7rem;
  font-weight: 650;
  letter-spacing: 0;
}

.metric-spark {
  flex: 0 1 108px;
  width: 108px;
  min-width: 76px;
  color: var(--metric-color);
  opacity: 0.86;
}

.metric-meta {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  margin-top: 2px;
  padding-top: 10px;
  border-top: 1px solid rgba(11, 29, 51, 0.07);
  color: var(--muted);
  font-size: 0.71rem;
}

.metric-meta > span:last-child {
  font-variant-numeric: tabular-nums;
  text-align: right;
}

.metric-state,
.event-status {
  display: inline-flex;
  align-items: center;
  width: max-content;
  padding: 2px 8px;
  border-radius: 999px;
  font-size: 0.68rem;
  font-weight: 750;
  line-height: 1.55;
  letter-spacing: 0.02em;
}

.metric-state.valid {
  color: var(--success);
  background: var(--success-soft);
}

.metric-state.stale,
.event-status.stale {
  color: var(--warning);
  background: var(--warning-soft);
}

.metric-state.invalid,
.event-status.invalid {
  color: var(--danger);
  background: var(--danger-soft);
}

.metric-state.empty {
  color: var(--muted);
  background: var(--surface-muted);
}

.panel {
  padding: 19px 20px 20px;
  background: var(--surface);
  border: 1px solid var(--border);
  border-radius: 20px;
  box-shadow: var(--shadow);
}

.chart-panel {
  position: relative;
}

.chart-panel::before {
  position: absolute;
  top: 0;
  left: 20px;
  width: 44px;
  height: 3px;
  border-radius: 0 0 3px 3px;
  background: var(--metric-color);
  content: "";
}

.panel-head {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 14px 24px;
  margin-bottom: 12px;
}

.panel-title {
  display: flex;
  align-items: flex-start;
  gap: 12px;
  min-width: 0;
}

.panel-icon {
  display: grid;
  flex: 0 0 auto;
  place-items: center;
  width: 36px;
  height: 36px;
  margin-top: 1px;
  padding: 8px;
  color: var(--metric-color);
  background: var(--metric-soft);
  border: 1px solid rgba(11, 29, 51, 0.06);
  border-radius: 11px;
}

h2 {
  margin: 0;
  color: var(--brand);
  font-size: 1.05rem;
  font-weight: 750;
  letter-spacing: -0.01em;
}

.panel-subtitle {
  margin: 6px 0 0;
  color: var(--muted);
  font-size: 0.8rem;
  line-height: 1.6;
  text-wrap: pretty;
}

.chart-controls {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 4px;
  padding: 4px;
  border: 1px solid var(--border);
  border-radius: 12px;
  background: var(--surface-muted);
}

.controls-label {
  margin-right: 2px;
  padding-left: 6px;
  color: var(--muted);
  font-family: var(--font-mono);
  font-size: 0.67rem;
  font-weight: 700;
  letter-spacing: 0.08em;
  white-space: nowrap;
}

.window-button {
  padding: 6px 12px;
  color: var(--muted);
  background: transparent;
  border: 0;
  border-radius: 8px;
  font-size: 0.73rem;
  font-weight: 650;
  cursor: pointer;
  transition:
    color 160ms ease,
    background-color 160ms ease,
    box-shadow 160ms ease;
}

.window-button:hover {
  color: var(--brand);
  background: var(--brand-soft);
}

.window-button[aria-pressed="true"] {
  color: #ffffff;
  background: var(--brand);
  box-shadow: 0 4px 10px rgba(11, 29, 51, 0.16);
}

.window-button:focus-visible {
  outline: 2px solid var(--brand);
  outline-offset: 1px;
}

.chart-legend {
  display: flex;
  flex-wrap: wrap;
  gap: 8px 15px;
  margin: 4px 0 8px;
  padding-top: 11px;
  border-top: 1px solid rgba(11, 29, 51, 0.07);
  color: var(--muted);
  font-size: 0.73rem;
}

.legend-item {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  white-space: nowrap;
}

.legend-line {
  display: inline-block;
  width: 18px;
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
  width: 18px;
  border-top: 2px dashed #b8ad9d;
}

.events-panel {
  padding-bottom: 16px;
}

.event-count {
  padding: 5px 10px;
  border: 1px solid rgba(11, 29, 51, 0.07);
  border-radius: 999px;
  background: var(--surface-muted);
  color: var(--muted);
  font-size: 0.71rem;
  font-weight: 650;
  white-space: nowrap;
}

.event-list {
  display: flex;
  flex-direction: column;
  margin: 6px 0 0;
  padding: 0;
  list-style: none;
}

.event-row {
  position: relative;
  display: grid;
  grid-template-columns: 64px minmax(0, 1fr) auto;
  align-items: center;
  gap: 12px;
  padding: 11px 10px 11px 22px;
  border-top: 1px solid rgba(11, 29, 51, 0.08);
  font-size: 0.8rem;
  border-radius: 8px;
  transition: background-color 160ms ease;
}

.event-row:first-child {
  border-top: 0;
}

.event-row::before {
  position: absolute;
  top: 50%;
  left: 5px;
  width: 6px;
  height: 6px;
  border-radius: 50%;
  background: var(--muted-light);
  content: "";
  transform: translateY(-50%);
}

.event-row.invalid::before {
  background: var(--danger);
}

.event-row.stale::before {
  background: var(--warning);
}

.event-row:hover {
  background: rgba(11, 29, 51, 0.025);
}

.event-time {
  color: var(--muted);
  font-family: var(--font-mono);
  font-size: 0.71rem;
  font-variant-numeric: tabular-nums;
}

.event-kind {
  color: var(--ink-soft);
  font-weight: 650;
}

.empty-note,
.mock-note {
  color: var(--muted);
  font-size: 0.78rem;
  line-height: 1.65;
}

.empty-note {
  margin: 6px 0 0;
  padding: 14px;
  border: 1px dashed var(--border);
  border-radius: 12px;
  background: rgba(248, 244, 236, 0.6);
  text-align: center;
}

.mock-note {
  display: flex;
  align-items: flex-start;
  gap: 12px;
  margin: 0;
  padding: 13px 15px;
  background: rgba(255, 253, 248, 0.62);
  border: 1px solid rgba(11, 29, 51, 0.1);
  border-radius: 14px;
}

.mock-note-tag {
  display: inline-flex;
  flex: 0 0 auto;
  margin-top: 2px;
  padding: 3px 7px;
  color: #ffffff;
  background: var(--brand);
  border-radius: 6px;
  font-family: var(--font-mono);
  font-size: 0.6rem;
  font-weight: 700;
  letter-spacing: 0.12em;
}

@media (max-width: 860px) {
  .page-heading {
    flex-direction: column;
    gap: 14px;
  }

  .sim-chip {
    margin-top: 0;
  }

  .metric-grid {
    grid-template-columns: 1fr;
  }

  .panel {
    padding: 16px;
  }
}

@media (max-width: 700px) {
  .session-bar {
    display: grid;
    grid-template-columns: repeat(2, minmax(0, 1fr));
    gap: 10px 12px;
    padding: 12px;
  }

  .session-live {
    grid-column: 1 / -1;
    margin-right: 0;
    padding: 0 0 8px;
    border-right: 0;
    border-bottom: 1px solid rgba(255, 255, 255, 0.14);
  }

  .session-field {
    display: flex;
    flex-direction: column;
    align-items: flex-start;
    gap: 2px;
    min-width: 0;
    margin-right: 0;
    padding-right: 0;
    border-right: 0;
    white-space: normal;
  }

  .session-field-last {
    grid-column: 1 / -1;
  }

  .session-bar strong {
    font-size: 0.73rem;
  }

  .chart-controls {
    width: 100%;
  }

  .window-button {
    flex: 1;
    text-align: center;
  }
}

@media (max-width: 520px) {
  .metric-card {
    padding: 15px 15px 13px;
  }

  .metric-main {
    gap: 8px;
  }

  .metric-spark {
    flex-basis: 88px;
    width: 88px;
  }

  .metric-value {
    font-size: 2rem;
  }

  .panel {
    padding: 14px;
  }

  .chart-panel::before {
    left: 14px;
  }

  .event-row {
    grid-template-columns: 52px minmax(0, 1fr) auto;
    gap: 8px;
    padding-left: 20px;
  }

  .chart-legend {
    gap: 8px 12px;
    font-size: 0.7rem;
  }
}
</style>
