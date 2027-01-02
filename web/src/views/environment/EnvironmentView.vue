<template>
  <section class="env-page">
    <div class="hig-page-head">
      <div>
        <h1 class="hig-title">环境监测与二维卡尔曼预测</h1>
        <p class="hig-subtitle">
          DHT11 空气温度 + BH1750 光照联合观测 · 二维常速度卡尔曼滤波 `[T, v]` · `+30s` 95% 置信锥 · 双侧 CUSUM 漂移告警
        </p>
      </div>
      <div class="scenario-strip" role="group" aria-label="场景注入">
        <button type="button" class="scenario-btn" @click="injectLuxHeatStep">
          <LucideIcon name="flame" :size="14" />
          <span>光照突变</span>
        </button>
        <button type="button" class="scenario-btn" @click="injectMissingGap">
          <LucideIcon name="wifi" :size="14" />
          <span>8s 缺测断线</span>
        </button>
        <button type="button" class="scenario-btn" @click="injectValidZero">
          <LucideIcon name="thermometer" :size="14" />
          <span>合法 0°C</span>
        </button>
        <button
          type="button"
          class="scenario-btn"
          :class="{ 'scenario-btn--active': !streaming }"
          @click="toggleStreaming"
        >
          <LucideIcon name="play" :size="14" />
          <span>{{ streaming ? '暂停流' : '继续流' }}</span>
        </button>
      </div>
    </div>

    <div class="env-kpis">
      <article class="hig-card env-kpi">
        <span class="env-kpi-label">滤波温度 T̂</span>
        <strong class="env-kpi-val tabular">
          {{ fmtTemp(analysis.summary.latestTemp) }}
        </strong>
        <span class="env-kpi-sub tabular">
          原始: {{ analysis.summary.latestRawTemp === null ? '缺测' : `${analysis.summary.latestRawTemp.toFixed(1)} °C` }}
        </span>
      </article>
      <article class="hig-card env-kpi">
        <span class="env-kpi-label">趋势斜率 v̂</span>
        <strong class="env-kpi-val tabular" :class="analysis.summary.latestVelocity >= 0.03 ? 'is-warm' : ''">
          {{ (analysis.summary.latestVelocity >= 0 ? '+' : '') + analysis.summary.latestVelocity.toFixed(3) }} °C/s
        </strong>
        <span class="env-kpi-sub tabular">+30s 预测: {{ fmtTemp(analysis.summary.forecastEndMean) }}</span>
      </article>
      <article class="hig-card env-kpi">
        <span class="env-kpi-label">光照度 BH1750</span>
        <strong class="env-kpi-val tabular">
          {{ analysis.summary.latestLux === null ? '缺测' : `${analysis.summary.latestLux} lx` }}
        </strong>
        <span class="env-kpi-sub">与温度时间轴严格对齐</span>
      </article>
      <article class="hig-card env-kpi">
        <span class="env-kpi-label">CUSUM / 缺测统计</span>
        <strong class="env-kpi-val tabular">
          {{ analysis.summary.alertCount }} 次 / {{ analysis.summary.missingCount }}s
        </strong>
        <span class="env-kpi-sub">缺测处断线，不补零</span>
      </article>
    </div>

    <div class="env-layout">
      <div class="hig-card chart-card" @mouseleave="hoverIdx = null">
        <div class="chart-card-head">
          <div class="chart-legend">
            <span class="legend-item"><i class="leg-dot leg-raw"></i>原始采样</span>
            <span class="legend-item"><i class="leg-dot leg-kf"></i>Kalman 滤波</span>
            <span class="legend-item"><i class="leg-dot leg-fc"></i>+30s 预测 / 95% CI</span>
            <span class="legend-item"><i class="leg-dot leg-miss"></i>缺测 · INVALID</span>
            <span class="legend-item"><i class="leg-dot leg-cusum"></i>CUSUM 突变</span>
          </div>
          <span class="hig-badge hig-badge--sim">SIM 实时流</span>
        </div>

        <div class="canvas-wrap" ref="tempWrapRef">
          <canvas
            ref="tempCanvasRef"
            class="env-canvas"
            @mousemove="onCanvasMove"
          ></canvas>
          <div
            v-if="tooltipData"
            class="env-tooltip glass3d"
            :style="{ left: `${tooltipPos.x}px`, top: `${tooltipPos.y}px` }"
          >
            <div class="tip-title tabular">t = {{ tooltipData.t }}s</div>
            <div class="tip-row"><span>原始</span><strong class="tabular">{{ tooltipData.raw }}</strong></div>
            <div class="tip-row"><span>Kalman</span><strong class="tabular">{{ tooltipData.kf }}</strong></div>
            <div class="tip-row"><span>斜率 v</span><strong class="tabular">{{ tooltipData.v }}</strong></div>
            <div class="tip-row"><span>光照</span><strong class="tabular">{{ tooltipData.lux }}</strong></div>
          </div>
        </div>

        <div class="subchart-head">
          <span>BH1750 光照度副图 (lx)</span>
          <span class="tabular" style="color: var(--muted)">同步时间轴</span>
        </div>
        <div class="canvas-wrap canvas-wrap--lux" ref="luxWrapRef">
          <canvas ref="luxCanvasRef" class="env-canvas env-canvas--lux"></canvas>
        </div>
      </div>

      <aside class="hig-card env-controls">
        <h2 class="panel-title">滤波与漂移检测参数</h2>

        <div class="slider-group">
          <div class="slider-label">
            <span>观测噪声 R</span>
            <strong class="tabular">{{ params.R.toFixed(2) }}</strong>
          </div>
          <input v-model.number="params.R" type="range" min="0.05" max="1.2" step="0.05" class="ios-range" />
          <span class="slider-hint">越大越平滑，滞后略增</span>
        </div>

        <div class="slider-group">
          <div class="slider-label">
            <span>过程噪声 Q</span>
            <strong class="tabular">{{ params.Q.toFixed(3) }}</strong>
          </div>
          <input v-model.number="params.Q" type="range" min="0.005" max="0.15" step="0.005" class="ios-range" />
          <span class="slider-hint">越大越敏感，预测锥更宽</span>
        </div>

        <div class="slider-group">
          <div class="slider-label">
            <span>CUSUM 阈值 h</span>
            <strong class="tabular">{{ params.hThresh.toFixed(2) }}</strong>
          </div>
          <input v-model.number="params.hThresh" type="range" min="0.6" max="3.5" step="0.1" class="ios-range" />
          <span class="slider-hint">越小越容易触发突变告警</span>
        </div>

        <div class="cusum-meters">
          <h3 class="meter-head">双侧 CUSUM 累计量</h3>
          <div class="meter-row">
            <span>S⁺ (升温漂移)</span>
            <strong class="tabular">{{ analysis.summary.sPos.toFixed(2) }} / {{ params.hThresh.toFixed(2) }}</strong>
          </div>
          <div class="meter-bar">
            <div
              class="meter-fill meter-fill--pos"
              :style="{ width: `${Math.min(100, (analysis.summary.sPos / params.hThresh) * 100)}%` }"
            ></div>
          </div>

          <div class="meter-row" style="margin-top: 10px">
            <span>S⁻ (降温漂移)</span>
            <strong class="tabular">{{ analysis.summary.sNeg.toFixed(2) }} / {{ params.hThresh.toFixed(2) }}</strong>
          </div>
          <div class="meter-bar">
            <div
              class="meter-fill meter-fill--neg"
              :style="{ width: `${Math.min(100, (analysis.summary.sNeg / params.hThresh) * 100)}%` }"
            ></div>
          </div>
        </div>
      </aside>
    </div>
  </section>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue'
import LucideIcon from '../../components/LucideIcon.vue'
import { workbenchStore } from '../../stores/workbenchStore.js'
import { runKalmanCusum, seedEnvHistory } from './kalmanCusum.js'

const rawBuffer = ref(seedEnvHistory(120))
const streaming = ref(true)
const params = reactive({
  R: 0.25,
  Q: 0.03,
  kSlack: 0.18,
  hThresh: 1.6,
})

const tempCanvasRef = ref(null)
const luxCanvasRef = ref(null)
const tempWrapRef = ref(null)
const luxWrapRef = ref(null)

const hoverIdx = ref(null)
const tooltipPos = reactive({ x: 16, y: 16 })

let tickTimer = null
let seqT = 120
let pendingMissing = 0
let pendingHeat = 0
let pendingZero = 0

const analysis = computed(() =>
  runKalmanCusum(rawBuffer.value, {
    R: params.R,
    Q: params.Q,
    kSlack: params.kSlack,
    hThresh: params.hThresh,
    forecastLen: 30,
  }),
)

const tooltipData = computed(() => {
  if (hoverIdx.value === null) return null
  const pts = analysis.value.points
  const p = pts[hoverIdx.value]
  if (!p) return null
  return {
    t: p.t,
    raw: p.rawTemp === null ? '缺测 (INVALID)' : `${p.rawTemp.toFixed(2)} °C`,
    kf: p.filtered === null ? '—' : `${p.filtered.toFixed(2)} °C`,
    v: `${p.velocity >= 0 ? '+' : ''}${p.velocity.toFixed(3)} °C/s`,
    lux: p.lux === null ? '缺测' : `${p.lux} lx`,
  }
})

function fmtTemp(v) {
  if (v === null || v === undefined || Number.isNaN(v)) return '—'
  return `${v.toFixed(2)} °C`
}

function injectLuxHeatStep() {
  pendingHeat = 18
  workbenchStore.showToast('已注入光照→升温阶跃，观察 CUSUM S⁺ 与预测斜率')
}

function injectMissingGap() {
  pendingMissing = 8
  workbenchStore.showToast('已注入 8s 缺测断线，曲线将断开且不补零')
}

function injectValidZero() {
  pendingZero = 6
  workbenchStore.showToast('已注入合法 0.0°C 冰点采样（非缺测）')
}

function toggleStreaming() {
  streaming.value = !streaming.value
  workbenchStore.showToast(streaming.value ? '已恢复实时采样流' : '已暂停采样流')
}

function pushNextSample() {
  const last = rawBuffer.value[rawBuffer.value.length - 1]
  const prevTemp = last && typeof last.temp === 'number' ? last.temp : 23.2
  const prevLux = last && typeof last.lux === 'number' ? last.lux : 340

  let sample
  if (pendingMissing > 0) {
    pendingMissing -= 1
    sample = { t: seqT, temp: null, lux: null, missing: true, label: 'INVALID' }
  } else if (pendingZero > 0) {
    pendingZero -= 1
    sample = { t: seqT, temp: 0.0, lux: 180, missing: false, label: 'ZERO' }
  } else if (pendingHeat > 0) {
    pendingHeat -= 1
    const nextLux = Math.min(1200, Math.round(prevLux + 40 + Math.sin(seqT) * 18))
    const nextTemp = Number((prevTemp + 0.24 + Math.sin(seqT * 1.4) * 0.09).toFixed(2))
    sample = { t: seqT, temp: nextTemp, lux: nextLux, missing: false, label: null }
  } else {
    const target = 24.4 + Math.sin(seqT / 15) * 0.45
    const nextTemp = Number((prevTemp + (target - prevTemp) * 0.14 + Math.sin(seqT * 1.9) * 0.12).toFixed(2))
    const nextLux = Math.max(0, Math.round(520 + Math.sin(seqT / 7) * 90 + Math.cos(seqT * 1.5) * 16))
    sample = { t: seqT, temp: nextTemp, lux: nextLux, missing: false, label: null }
  }

  seqT += 1
  const next = rawBuffer.value.slice(1)
  next.push(sample)
  rawBuffer.value = next
}

function setupCanvas(canvas, wrap) {
  if (!canvas || !wrap) return null
  const rect = wrap.getBoundingClientRect()
  const dpr = window.devicePixelRatio || 1
  const w = Math.max(260, Math.floor(rect.width))
  const h = Math.max(120, Math.floor(rect.height))
  if (canvas.width !== w * dpr || canvas.height !== h * dpr) {
    canvas.width = w * dpr
    canvas.height = h * dpr
  }
  const ctx = canvas.getContext('2d')
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  return { ctx, w, h }
}

function onCanvasMove(ev) {
  const wrap = tempWrapRef.value
  if (!wrap) return
  const rect = wrap.getBoundingClientRect()
  const x = ev.clientX - rect.left
  const padL = 46
  const padR = 16
  const plotW = Math.max(1, rect.width - padL - padR)
  const totalSlots = analysis.value.points.length + analysis.value.forecast.length
  const ratio = (x - padL) / plotW
  const idx = Math.round(ratio * (totalSlots - 1))
  if (idx >= 0 && idx < analysis.value.points.length) {
    hoverIdx.value = idx
    tooltipPos.x = Math.min(Math.max(12, x + 14), rect.width - 178)
    tooltipPos.y = Math.max(12, ev.clientY - rect.top - 52)
  } else {
    hoverIdx.value = null
  }
}

function drawCharts() {
  const isDark = workbenchStore.theme === 'dark'
  const gridColor = isDark ? 'rgba(255,255,255,0.08)' : 'rgba(15,23,42,0.08)'
  const textColor = isDark ? '#a1a1aa' : '#6e6e73'

  const pts = analysis.value.points
  const fc = analysis.value.forecast
  const total = pts.length + fc.length

  // Temperature chart
  const tc = setupCanvas(tempCanvasRef.value, tempWrapRef.value)
  if (tc && total > 1) {
    const { ctx, w, h } = tc
    ctx.clearRect(0, 0, w, h)
    const padL = 46
    const padR = 16
    const padT = 16
    const padB = 26
    const plotW = w - padL - padR
    const plotH = h - padT - padB

    let minT = Infinity
    let maxT = -Infinity
    for (const p of pts) {
      if (p.rawTemp !== null) {
        minT = Math.min(minT, p.rawTemp)
        maxT = Math.max(maxT, p.rawTemp)
      }
      if (p.filtered !== null) {
        minT = Math.min(minT, p.filtered)
        maxT = Math.max(maxT, p.filtered)
      }
    }
    for (const f of fc) {
      minT = Math.min(minT, f.lower)
      maxT = Math.max(maxT, f.upper)
    }
    if (!Number.isFinite(minT)) {
      minT = 20
      maxT = 28
    }
    const span = Math.max(2, maxT - minT)
    minT -= span * 0.12
    maxT += span * 0.12

    const xOf = (idx) => padL + (idx / (total - 1)) * plotW
    const yOf = (val) => padT + (1 - (val - minT) / (maxT - minT)) * plotH

    // Grid
    ctx.strokeStyle = gridColor
    ctx.lineWidth = 1
    ctx.fillStyle = textColor
    ctx.font = '11px -apple-system, BlinkMacSystemFont, sans-serif'
    ctx.textAlign = 'right'
    ctx.textBaseline = 'middle'
    for (let g = 0; g <= 4; g += 1) {
      const y = padT + (g / 4) * plotH
      const val = maxT - (g / 4) * (maxT - minT)
      ctx.beginPath()
      ctx.moveTo(padL, y)
      ctx.lineTo(w - padR, y)
      ctx.stroke()
      ctx.fillText(`${val.toFixed(1)}°`, padL - 6, y)
    }

    // Missing hatched bands
    let gapStart = null
    for (let i = 0; i <= pts.length; i += 1) {
      const isMiss = i < pts.length && pts[i].missing
      if (isMiss && gapStart === null) gapStart = i
      if (!isMiss && gapStart !== null) {
        const x1 = xOf(gapStart)
        const x2 = xOf(Math.max(gapStart, i - 1)) + Math.max(4, plotW / total)
        ctx.save()
        ctx.fillStyle = 'rgba(255, 59, 48, 0.12)'
        ctx.fillRect(x1, padT, x2 - x1, plotH)
        ctx.strokeStyle = 'rgba(255, 59, 48, 0.35)'
        ctx.beginPath()
        for (let sx = x1 - plotH; sx < x2 + plotH; sx += 8) {
          ctx.moveTo(sx, padT)
          ctx.lineTo(sx + plotH, padT + plotH)
        }
        ctx.clip()
        ctx.stroke()
        ctx.restore()
        gapStart = null
      }
    }

    // CUSUM alert markers
    for (let i = 0; i < pts.length; i += 1) {
      if (pts[i].cusumDir) {
        const x = xOf(i)
        ctx.fillStyle = pts[i].cusumDir === 'up' ? 'rgba(255, 149, 0, 0.18)' : 'rgba(10, 132, 255, 0.16)'
        ctx.fillRect(x - 3, padT, 6, plotH)
      }
    }

    // Forecast separator
    const splitX = xOf(pts.length - 1)
    ctx.save()
    ctx.setLineDash([4, 4])
    ctx.strokeStyle = isDark ? 'rgba(255,255,255,0.28)' : 'rgba(15,23,42,0.24)'
    ctx.beginPath()
    ctx.moveTo(splitX, padT)
    ctx.lineTo(splitX, padT + plotH)
    ctx.stroke()
    ctx.restore()

    // Forecast 95% CI cone
    if (fc.length > 0) {
      ctx.beginPath()
      ctx.moveTo(xOf(pts.length - 1), yOf(pts[pts.length - 1].filtered ?? fc[0].mean))
      for (let i = 0; i < fc.length; i += 1) {
        ctx.lineTo(xOf(pts.length + i), yOf(fc[i].upper))
      }
      for (let i = fc.length - 1; i >= 0; i -= 1) {
        ctx.lineTo(xOf(pts.length + i), yOf(fc[i].lower))
      }
      ctx.closePath()
      ctx.fillStyle = 'rgba(0, 122, 255, 0.14)'
      ctx.fill()
    }

    // Raw temperature curve (breaks on missing)
    ctx.beginPath()
    let drawing = false
    for (let i = 0; i < pts.length; i += 1) {
      const val = pts[i].rawTemp
      if (val === null) {
        drawing = false
        continue
      }
      const x = xOf(i)
      const y = yOf(val)
      if (!drawing) {
        ctx.moveTo(x, y)
        drawing = true
      } else {
        ctx.lineTo(x, y)
      }
    }
    ctx.strokeStyle = isDark ? 'rgba(255,255,255,0.34)' : 'rgba(60,60,67,0.34)'
    ctx.lineWidth = 1.4
    ctx.stroke()

    // Kalman filtered curve
    ctx.beginPath()
    drawing = false
    for (let i = 0; i < pts.length; i += 1) {
      const val = pts[i].filtered
      if (val === null) {
        drawing = false
        continue
      }
      const x = xOf(i)
      const y = yOf(val)
      if (!drawing) {
        ctx.moveTo(x, y)
        drawing = true
      } else {
        ctx.lineTo(x, y)
      }
    }
    ctx.strokeStyle = '#007aff'
    ctx.lineWidth = 2.4
    ctx.stroke()

    // Forecast mean dashed curve
    if (fc.length > 0) {
      ctx.save()
      ctx.setLineDash([6, 4])
      ctx.beginPath()
      ctx.moveTo(xOf(pts.length - 1), yOf(pts[pts.length - 1].filtered ?? fc[0].mean))
      for (let i = 0; i < fc.length; i += 1) {
        ctx.lineTo(xOf(pts.length + i), yOf(fc[i].mean))
      }
      ctx.strokeStyle = '#0a84ff'
      ctx.lineWidth = 2.2
      ctx.stroke()
      ctx.restore()
    }

    // Hover cursor
    if (hoverIdx.value !== null && hoverIdx.value < pts.length) {
      const hx = xOf(hoverIdx.value)
      ctx.strokeStyle = 'rgba(0, 122, 255, 0.5)'
      ctx.lineWidth = 1
      ctx.beginPath()
      ctx.moveTo(hx, padT)
      ctx.lineTo(hx, padT + plotH)
      ctx.stroke()
    }

    // X labels
    ctx.fillStyle = textColor
    ctx.textAlign = 'center'
    ctx.textBaseline = 'top'
    ctx.fillText('观测窗口', padL + (pts.length / total) * plotW * 0.5, padT + plotH + 6)
    ctx.fillText('+30s 预测', splitX + (fc.length / total) * plotW * 0.5, padT + plotH + 6)
  }

  // Lux sub-chart
  const lc = setupCanvas(luxCanvasRef.value, luxWrapRef.value)
  if (lc && total > 1) {
    const { ctx, w, h } = lc
    ctx.clearRect(0, 0, w, h)
    const padL = 46
    const padR = 16
    const padT = 10
    const padB = 18
    const plotW = w - padL - padR
    const plotH = h - padT - padB
    const maxLux = Math.max(1000, ...pts.map((p) => p.lux ?? 0))
    const xOf = (idx) => padL + (idx / (total - 1)) * plotW
    const yOf = (val) => padT + (1 - val / maxLux) * plotH

    ctx.strokeStyle = gridColor
    ctx.beginPath()
    ctx.moveTo(padL, padT + plotH)
    ctx.lineTo(w - padR, padT + plotH)
    ctx.stroke()

    ctx.fillStyle = textColor
    ctx.font = '10px -apple-system, BlinkMacSystemFont, sans-serif'
    ctx.textAlign = 'right'
    ctx.fillText(`${maxLux}`, padL - 6, padT + 8)
    ctx.fillText('0', padL - 6, padT + plotH)

    ctx.beginPath()
    let drawing = false
    for (let i = 0; i < pts.length; i += 1) {
      const val = pts[i].lux
      if (val === null) {
        drawing = false
        continue
      }
      const x = xOf(i)
      const y = yOf(val)
      if (!drawing) {
        ctx.moveTo(x, y)
        drawing = true
      } else {
        ctx.lineTo(x, y)
      }
    }
    ctx.strokeStyle = '#ff9500'
    ctx.lineWidth = 2
    ctx.stroke()
  }
}

watch([analysis, () => workbenchStore.theme, hoverIdx], () => {
  drawCharts()
})

onMounted(() => {
  drawCharts()
  window.addEventListener('resize', drawCharts)
  tickTimer = setInterval(() => {
    if (streaming.value) {
      pushNextSample()
    }
  }, 1000)
})

onBeforeUnmount(() => {
  window.removeEventListener('resize', drawCharts)
  if (tickTimer) {
    clearInterval(tickTimer)
    tickTimer = null
  }
})
</script>

<style scoped>
.env-page {
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.scenario-strip {
  display: flex;
  flex-wrap: wrap;
  gap: 8px;
}

.env-kpis {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 14px;
}

.env-kpi {
  padding: 16px 18px;
  display: flex;
  flex-direction: column;
  gap: 4px;
}

.env-kpi-label {
  font-size: 0.78rem;
  color: var(--muted);
  font-weight: 600;
}

.env-kpi-val {
  font-size: 1.55rem;
  letter-spacing: -0.025em;
  color: var(--ink);
}

.env-kpi-val.is-warm {
  color: var(--ios-orange);
}

.env-kpi-sub {
  font-size: 0.76rem;
  color: var(--muted);
}

.env-layout {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 290px;
  gap: 16px;
  align-items: start;
}

.chart-card {
  display: flex;
  flex-direction: column;
  gap: 12px;
}

.chart-card-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  flex-wrap: wrap;
}

.chart-legend {
  display: flex;
  flex-wrap: wrap;
  gap: 12px;
  font-size: 0.78rem;
  color: var(--ink-soft);
}

.legend-item {
  display: inline-flex;
  align-items: center;
  gap: 6px;
}

.leg-dot {
  width: 10px;
  height: 10px;
  border-radius: 3px;
}

.leg-raw { background: rgba(120, 120, 128, 0.55); }
.leg-kf { background: #007aff; }
.leg-fc { background: rgba(0, 122, 255, 0.35); border: 1px dashed #0a84ff; }
.leg-miss { background: rgba(255, 59, 48, 0.35); }
.leg-cusum { background: #ff9500; }

.canvas-wrap {
  position: relative;
  width: 100%;
  height: 290px;
}

.canvas-wrap--lux {
  height: 120px;
}

.env-canvas {
  width: 100%;
  height: 100%;
  display: block;
}

.subchart-head {
  display: flex;
  justify-content: space-between;
  font-size: 0.78rem;
  font-weight: 600;
  color: var(--ink-soft);
  padding-top: 6px;
  border-top: 1px solid var(--border);
}

.env-tooltip {
  position: absolute;
  min-width: 156px;
  padding: 10px 12px;
  border-radius: 14px;
  color: #f5f5f7;
  font-size: 0.76rem;
  pointer-events: none;
  z-index: 10;
}

.tip-title {
  font-weight: 700;
  margin-bottom: 4px;
  color: #7dd3fc;
}

.tip-row {
  display: flex;
  justify-content: space-between;
  gap: 10px;
  line-height: 1.5;
}

.env-controls {
  display: flex;
  flex-direction: column;
  gap: 14px;
}

.panel-title {
  margin: 0;
  font-size: 1rem;
  font-weight: 700;
}

.slider-group {
  display: flex;
  flex-direction: column;
  gap: 5px;
}

.slider-label {
  display: flex;
  justify-content: space-between;
  font-size: 0.82rem;
}

.slider-hint {
  font-size: 0.73rem;
  color: var(--muted);
}

.cusum-meters {
  margin-top: 6px;
  padding-top: 12px;
  border-top: 1px solid var(--border);
}

.meter-head {
  margin: 0 0 8px;
  font-size: 0.84rem;
  font-weight: 700;
}

.meter-row {
  display: flex;
  justify-content: space-between;
  font-size: 0.76rem;
  margin-bottom: 4px;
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
  transition: width 220ms ease;
}

.meter-fill--pos {
  background: linear-gradient(90deg, #ff9500, #ff3b30);
}

.meter-fill--neg {
  background: linear-gradient(90deg, #34c759, #007aff);
}

@media (max-width: 1024px) {
  .env-kpis {
    grid-template-columns: repeat(2, minmax(0, 1fr));
  }
  .env-layout {
    grid-template-columns: 1fr;
  }
}
</style>
