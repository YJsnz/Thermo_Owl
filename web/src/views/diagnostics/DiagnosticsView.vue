<template>
  <section class="diag-page">
    <div class="hig-page-head">
      <div>
        <h1 class="hig-title">ADS 九线程调度与系统诊断</h1>
        <p class="hig-subtitle">
          B / C / D 调度模式切换 · 高显示负载压力注入 · Perfetto 风格实时九线程甘特图 · 栈高水位与堆余量监控
        </p>
      </div>
      <div class="diag-toolbar">
        <div class="ios-segmented" role="tablist" aria-label="调度模式">
          <button
            v-for="m in modes"
            :key="m.id"
            type="button"
            class="ios-seg-btn"
            :class="{ 'ios-seg-btn--active': mode === m.id }"
            @click="mode = m.id"
          >
            {{ m.label }}
          </button>
        </div>

        <label class="toggle-chip">
          <span>高显示负载</span>
          <span class="ios-switch">
            <input v-model="highLoad" type="checkbox" />
            <span class="ios-switch-track"></span>
          </span>
        </label>

        <button type="button" class="scenario-btn" @click="triggerStopPreempt">
          <LucideIcon name="octagon-x" :size="14" />
          <span>触发 STOP 抢占</span>
        </button>
      </div>
    </div>

    <div class="diag-kpis">
      <article class="hig-card diag-kpi">
        <span class="kpi-label">期限错过 Miss</span>
        <strong class="kpi-val tabular" :class="currentStats.miss > 0 ? 'is-bad' : 'is-ok'">
          {{ currentStats.miss }}
        </strong>
        <span class="kpi-sub">关键任务 Deadline Miss 计数</span>
      </article>
      <article class="hig-card diag-kpi">
        <span class="kpi-label">推迟 Defer</span>
        <strong class="kpi-val tabular">{{ currentStats.defer }}</strong>
        <span class="kpi-sub">弹性推迟低优先级显示/日志</span>
      </article>
      <article class="hig-card diag-kpi">
        <span class="kpi-label">丢帧 Drop</span>
        <strong class="kpi-val tabular">{{ currentStats.drop }}</strong>
        <span class="kpi-sub">HI 模式安全丢弃 LO 刷新</span>
      </article>
      <article class="hig-card diag-kpi">
        <span class="kpi-label">采集抖动 Jitter</span>
        <strong class="kpi-val tabular">{{ currentStats.jitterMs.toFixed(1) }} ms</strong>
        <span class="kpi-sub">SensorTask 周期 p99 抖动</span>
      </article>
    </div>

    <div class="hig-card gantt-card">
      <div class="card-head">
        <div>
          <h2 class="panel-title">九线程实时执行甘特图（Perfetto 风格）</h2>
          <p class="panel-sub">实时滚动 600ms 窗口 · 颜色区分 HI 关键 / 弹性 / 后台线程</p>
        </div>
        <span class="hig-badge" :class="stopFlash > 0 ? 'hig-badge--warn' : 'hig-badge--sim'">
          {{ stopFlash > 0 ? 'STOP 抢占中' : `模式 ${mode}` }}
        </span>
      </div>
      <div class="gantt-wrap" ref="ganttWrapRef">
        <canvas ref="ganttCanvasRef" class="gantt-canvas"></canvas>
      </div>
    </div>

    <div class="diag-grid">
      <div class="hig-card">
        <div class="card-head">
          <h2 class="panel-title">A/B/C/D 基准对比</h2>
          <span class="hig-badge hig-badge--sim">仿真基准</span>
        </div>
        <div class="bench-chart">
          <div v-for="b in benchmarks" :key="b.id" class="bench-col">
            <div class="bench-bars">
              <div class="bench-bar bench-bar--miss" :style="{ height: `${b.miss * 4.5 + 4}px` }" :title="`Miss: ${b.miss}`"></div>
              <div class="bench-bar bench-bar--jitter" :style="{ height: `${b.jitter * 6}px` }" :title="`Jitter: ${b.jitter}ms`"></div>
              <div class="bench-bar bench-bar--drop" :style="{ height: `${b.drop * 3.5 + 4}px` }" :title="`Drop: ${b.drop}`"></div>
            </div>
            <span class="bench-label">{{ b.id }}</span>
          </div>
        </div>
        <div class="bench-legend">
          <span><i class="bdot bdot-miss"></i>Miss</span>
          <span><i class="bdot bdot-jitter"></i>Jitter (ms)</span>
          <span><i class="bdot bdot-drop"></i>Drop</span>
        </div>
      </div>

      <div class="hig-card">
        <div class="card-head">
          <h2 class="panel-title">九线程栈高水位（75% 告警线）</h2>
          <span class="tabular" style="font-size: 0.78rem; color: var(--muted)">最大 {{ maxStackPct }}%</span>
        </div>
        <div class="stack-list">
          <div v-for="t in stackStats" :key="t.name" class="stack-row">
            <span class="stack-name">{{ t.name }}</span>
            <div class="stack-track">
              <div
                class="stack-fill"
                :class="{ 'stack-fill--warn': t.pct >= 75 }"
                :style="{ width: `${t.pct}%` }"
              ></div>
              <span class="stack-line" title="75% 安全阈值"></span>
            </div>
            <span class="stack-pct tabular" :class="{ 'is-bad': t.pct >= 75 }">{{ t.pct }}%</span>
          </div>
        </div>
      </div>

      <div class="hig-card">
        <div class="card-head">
          <h2 class="panel-title">堆内存与 ADS 负载反馈</h2>
          <span class="tabular" style="font-size: 0.78rem; color: var(--muted)">空闲 {{ heapFreeKb }} KB</span>
        </div>
        <svg class="heap-svg" viewBox="0 0 320 120" preserveAspectRatio="none" aria-label="堆内存余量趋势">
          <path :d="heapAreaPath" fill="rgba(52, 199, 89, 0.16)" />
          <path :d="heapLinePath" fill="none" stroke="#34c759" stroke-width="2.4" />
          <line x1="0" y1="88" x2="320" y2="88" stroke="#ff3b30" stroke-width="1.4" stroke-dasharray="4 4" />
        </svg>
        <div class="feedback-meter">
          <div class="meter-row">
            <span>ADS 利用率反馈 U(t)</span>
            <strong class="tabular">{{ utilizationPct }}%</strong>
          </div>
          <div class="meter-bar">
            <div
              class="meter-fill"
              :style="{
                width: `${utilizationPct}%`,
                background: utilizationPct > 85 ? 'var(--ios-red)' : utilizationPct > 68 ? 'var(--ios-orange)' : 'var(--ios-blue)',
              }"
            ></div>
          </div>
        </div>
      </div>
    </div>
  </section>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import LucideIcon from '../../components/LucideIcon.vue'
import { workbenchStore } from '../../stores/workbenchStore.js'

const modes = [
  { id: 'B', label: 'B 固定优先级' },
  { id: 'C', label: 'C 弹性降级' },
  { id: 'D', label: 'D EDF-VD' },
]

const threads = [
  { name: 'StopGuard', color: '#ff3b30', period: 90, baseDur: 10 },
  { name: 'SensorTask', color: '#007aff', period: 110, baseDur: 22 },
  { name: 'MotionTask', color: '#ff9500', period: 130, baseDur: 26 },
  { name: 'KalmanTask', color: '#34c759', period: 145, baseDur: 18 },
  { name: 'ReconTask', color: '#af52de', period: 180, baseDur: 34 },
  { name: 'UartBridge', color: '#0a84ff', period: 120, baseDur: 16 },
  { name: 'OledUiTask', color: '#5856d6', period: 160, baseDur: 30 },
  { name: 'MqttTask', color: '#30b0c7', period: 210, baseDur: 24 },
  { name: 'LogTask', color: '#8e8e93', period: 250, baseDur: 20 },
]

const mode = ref('D')
const highLoad = ref(false)
const stopFlash = ref(0)
const ganttCanvasRef = ref(null)
const ganttWrapRef = ref(null)

let rafId = null
let simTime = 0

const currentStats = computed(() => {
  const load = highLoad.value ? 1 : 0
  if (mode.value === 'B') {
    return { miss: 4 + load * 9, defer: 2, drop: 0, jitterMs: 5.4 + load * 6.8 }
  }
  if (mode.value === 'C') {
    return { miss: load * 2, defer: 8 + load * 7, drop: 3 + load * 5, jitterMs: 2.3 + load * 2.1 }
  }
  return { miss: 0, defer: 5 + load * 6, drop: 2 + load * 4, jitterMs: 1.2 + load * 0.9 }
})

const benchmarks = computed(() => {
  const load = highLoad.value ? 1 : 0
  return [
    { id: 'A 轮询', miss: 12 + load * 8, jitter: 10.5 + load * 4, drop: 0 },
    { id: 'B 固定', miss: 4 + load * 9, jitter: 5.4 + load * 6.8, drop: 0 },
    { id: 'C 弹性', miss: load * 2, jitter: 2.3 + load * 2.1, drop: 3 + load * 5 },
    { id: 'D EDF-VD', miss: 0, jitter: 1.2 + load * 0.9, drop: 2 + load * 4 },
  ]
})

const stackStats = computed(() => [
  { name: 'StopGuard', pct: 34 },
  { name: 'SensorTask', pct: 52 },
  { name: 'MotionTask', pct: 58 },
  { name: 'KalmanTask', pct: 61 },
  { name: 'ReconTask', pct: highLoad.value ? 78 : 69 },
  { name: 'UartBridge', pct: 48 },
  { name: 'OledUiTask', pct: highLoad.value ? 76 : 64 },
  { name: 'MqttTask', pct: 55 },
  { name: 'LogTask', pct: 41 },
])

const maxStackPct = computed(() => Math.max(...stackStats.value.map((s) => s.pct)))

const utilizationPct = computed(() => {
  const base = mode.value === 'B' ? 76 : mode.value === 'C' ? 68 : 63
  return Math.min(98, base + (highLoad.value ? 22 : 0))
})

const heapFreeKb = computed(() => (highLoad.value ? 86 : 112))

const heapSeries = computed(() =>
  highLoad.value
    ? [120, 114, 108, 96, 92, 88, 90, 86, 84, 86, 88, 86]
    : [128, 126, 122, 118, 116, 114, 115, 112, 111, 112, 114, 112],
)

const heapLinePath = computed(() => {
  const pts = heapSeries.value
  return pts
    .map((v, i) => {
      const x = (i / (pts.length - 1)) * 320
      const y = 116 - ((v - 60) / 80) * 102
      return `${i === 0 ? 'M' : 'L'}${x.toFixed(1)},${y.toFixed(1)}`
    })
    .join(' ')
})

const heapAreaPath = computed(() => `${heapLinePath.value} L320,120 L0,120 Z`)

function triggerStopPreempt() {
  stopFlash.value = 90
  workbenchStore.showToast('STOP_GUARD 已在 0.8ms 内抢占低优先级线程')
}

watch(
  () => workbenchStore.emergencyStopSeq,
  () => {
    stopFlash.value = 90
  },
)

function drawGantt() {
  const canvas = ganttCanvasRef.value
  const wrap = ganttWrapRef.value
  if (!canvas || !wrap) return
  const rect = wrap.getBoundingClientRect()
  const dpr = window.devicePixelRatio || 1
  const w = Math.max(280, Math.floor(rect.width))
  const h = Math.max(220, Math.floor(rect.height))
  if (canvas.width !== w * dpr || canvas.height !== h * dpr) {
    canvas.width = w * dpr
    canvas.height = h * dpr
  }
  const ctx = canvas.getContext('2d')
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  ctx.clearRect(0, 0, w, h)

  const isDark = workbenchStore.theme === 'dark'
  const labelW = 92
  const plotW = w - labelW - 12
  const rowH = h / threads.length

  ctx.font = '11px -apple-system, BlinkMacSystemFont, sans-serif'
  ctx.textBaseline = 'middle'

  const winMs = 600
  const tStart = simTime - winMs

  threads.forEach((th, idx) => {
    const y = idx * rowH
    ctx.fillStyle = isDark ? 'rgba(255,255,255,0.03)' : idx % 2 === 0 ? 'rgba(15,23,42,0.025)' : 'transparent'
    ctx.fillRect(0, y, w, rowH)

    ctx.fillStyle = isDark ? '#d1d1d6' : '#3a3a3c'
    ctx.textAlign = 'left'
    ctx.fillText(th.name, 8, y + rowH / 2)

    const isDropped =
      (mode.value === 'C' || mode.value === 'D') &&
      highLoad.value &&
      (th.name === 'OledUiTask' || th.name === 'LogTask')

    const durMul = highLoad.value && th.name === 'OledUiTask' ? 2.1 : 1
    const dur = th.baseDur * durMul
    const first = Math.floor(tStart / th.period) * th.period

    for (let s = first; s < simTime + th.period; s += th.period) {
      const start = s + (idx % 3) * 8
      const end = start + dur
      const x1 = labelW + ((start - tStart) / winMs) * plotW
      const x2 = labelW + ((end - tStart) / winMs) * plotW
      if (x2 < labelW || x1 > w - 12) continue

      const drawX = Math.max(labelW, x1)
      const drawW = Math.min(w - 12, x2) - drawX
      if (drawW <= 1) continue

      ctx.fillStyle = isDropped && ((s / th.period) | 0) % 2 === 0 ? 'rgba(142,142,147,0.32)' : th.color
      ctx.beginPath()
      ctx.roundRect(drawX, y + 5, drawW, rowH - 10, 4)
      ctx.fill()
    }
  })

  if (stopFlash.value > 0) {
    ctx.fillStyle = 'rgba(255, 59, 48, 0.14)'
    ctx.fillRect(labelW, 0, plotW, h)
    stopFlash.value -= 1
  }
}

function loop() {
  simTime += 2.4
  drawGantt()
  rafId = requestAnimationFrame(loop)
}

onMounted(() => {
  rafId = requestAnimationFrame(loop)
})

onBeforeUnmount(() => {
  if (rafId !== null) {
    cancelAnimationFrame(rafId)
    rafId = null
  }
})
</script>

<style scoped>
.diag-page {
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.diag-toolbar {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 10px;
}

.toggle-chip {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  padding: 5px 10px;
  border-radius: 999px;
  background: var(--surface);
  border: 1px solid var(--border);
  font-size: 0.8rem;
  font-weight: 600;
}

.diag-kpis {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 14px;
}

.diag-kpi {
  padding: 16px 18px;
  display: flex;
  flex-direction: column;
  gap: 4px;
}

.kpi-label { font-size: 0.78rem; color: var(--muted); font-weight: 600; }
.kpi-val { font-family: var(--font-sans); font-size: 1.45rem; font-weight: 600; letter-spacing: -0.025em; line-height: 1.15; font-variant-numeric: tabular-nums; }
.kpi-val.is-bad { color: var(--ios-red); }
.kpi-val.is-ok { color: var(--ios-green); }
.kpi-sub { font-size: 0.75rem; color: var(--muted); }

.gantt-card {
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.card-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
}

.panel-title { margin: 0; font-size: 0.98rem; font-weight: 700; }
.panel-sub { margin: 2px 0 0; font-size: 0.76rem; color: var(--muted); }

.gantt-wrap {
  width: 100%;
  height: 256px;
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

.diag-grid {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 16px;
}

.bench-chart {
  display: flex;
  justify-content: space-around;
  align-items: flex-end;
  height: 140px;
  padding: 14px 4px 4px;
  border-bottom: 1px solid var(--border);
}

.bench-col {
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 6px;
}

.bench-bars {
  display: flex;
  align-items: flex-end;
  gap: 4px;
  height: 112px;
}

.bench-bar {
  width: 11px;
  border-radius: 4px 4px 0 0;
  transition: height 240ms ease;
}

.bench-bar--miss { background: var(--ios-red); }
.bench-bar--jitter { background: var(--ios-orange); }
.bench-bar--drop { background: var(--ios-blue); }

.bench-label { font-size: 0.74rem; color: var(--muted); font-weight: 600; }

.bench-legend {
  display: flex;
  gap: 12px;
  margin-top: 8px;
  font-size: 0.74rem;
  color: var(--muted);
}

.bdot {
  display: inline-block;
  width: 8px;
  height: 8px;
  border-radius: 2px;
  margin-right: 4px;
}
.bdot-miss { background: var(--ios-red); }
.bdot-jitter { background: var(--ios-orange); }
.bdot-drop { background: var(--ios-blue); }

.stack-list {
  display: flex;
  flex-direction: column;
  gap: 7px;
  margin-top: 10px;
}

.stack-row {
  display: grid;
  grid-template-columns: 78px 1fr 38px;
  align-items: center;
  gap: 8px;
  font-size: 0.75rem;
}

.stack-name { color: var(--ink-soft); }

.stack-track {
  position: relative;
  height: 8px;
  border-radius: 999px;
  background: var(--surface-muted);
  overflow: hidden;
}

.stack-fill {
  height: 100%;
  border-radius: 999px;
  background: var(--ios-blue);
  transition: width 220ms ease;
}

.stack-fill--warn { background: var(--ios-red); }

.stack-line {
  position: absolute;
  top: 0;
  bottom: 0;
  left: 75%;
  width: 1.5px;
  background: var(--ios-red);
}

.stack-pct { text-align: right; font-weight: 600; }
.stack-pct.is-bad { color: var(--ios-red); }

.heap-svg {
  width: 100%;
  height: 112px;
  margin-top: 10px;
  display: block;
}

.feedback-meter {
  margin-top: 10px;
}

.meter-row {
  display: flex;
  justify-content: space-between;
  font-size: 0.78rem;
  margin-bottom: 5px;
}

.meter-bar {
  height: 8px;
  border-radius: 999px;
  background: var(--surface-muted);
  overflow: hidden;
}

.meter-fill {
  height: 100%;
  border-radius: 999px;
  transition: width 240ms ease;
}

@media (max-width: 1024px) {
  .diag-kpis {
    grid-template-columns: repeat(2, minmax(0, 1fr));
  }
  .diag-grid {
    grid-template-columns: 1fr;
  }
}
</style>
