<template>
  <section class="map-page">
    <!-- Top 5-Card KPI Strip -->
    <div class="map-kpis">
      <article class="hig-card map-kpi">
        <span class="kpi-label">最高热点 Tmax</span>
        <strong class="kpi-val is-hot">{{ fieldStats.max.toFixed(1) }} °C</strong>
        <span class="kpi-sub">({{ panOf(hotspot.x) }}°, {{ tiltOf(hotspot.y) }}°)</span>
      </article>
      <article class="hig-card map-kpi">
        <span class="kpi-label">平均场温 Tavg</span>
        <strong class="kpi-val">{{ fieldStats.avg.toFixed(1) }} °C</strong>
        <span class="kpi-sub">温差 Δ {{ (fieldStats.max - fieldStats.min).toFixed(1) }}°C</span>
      </article>
      <article class="hig-card map-kpi">
        <span class="kpi-label">最低冷点 Tmin</span>
        <strong class="kpi-val is-cool">{{ fieldStats.min.toFixed(1) }} °C</strong>
        <span class="kpi-sub">({{ panOf(coldspot.x) }}°, {{ tiltOf(coldspot.y) }}°)</span>
      </article>
      <article class="hig-card map-kpi">
        <span class="kpi-label">扫描覆盖率</span>
        <strong class="kpi-val">{{ Math.round(scanProgress * 100) }}%</strong>
        <span class="kpi-sub">
          <span class="state-dot" :class="scanning ? 'is-live' : ''"></span>
          {{ scanning ? '蛇形扫描中' : '已暂停就绪' }}
        </span>
      </article>
      <article class="hig-card map-kpi">
        <span class="kpi-label">云台姿态 Pan/Tilt</span>
        <strong class="kpi-val">{{ panDeg }}° / {{ tiltDeg }}°</strong>
        <span class="kpi-sub">激光瞄准：{{ laserOn ? '已开启' : '关闭' }}</span>
      </article>
    </div>

    <!-- Main 2-Column Flush Layout -->
    <div class="map-layout">
      <!-- Left Column: Thermal Stage + Cross-Section Profile -->
      <div class="map-main">
        <div
          ref="stageRef"
          class="map-stage hig-card"
          @pointermove="onStageMove"
          @pointerleave="probe = null"
          @click="onStageClick"
        >
          <canvas ref="mapCanvasRef" class="map-canvas"></canvas>

          <!-- Floating Glass Top-Left HUD -->
          <div class="hud-top glass3d" @click.stop @pointerdown.stop>
            <div class="hud-seg" role="tablist" aria-label="对比模式">
              <button
                v-for="c in compareModes"
                :key="c.id"
                type="button"
                class="hud-seg-btn"
                :class="{ 'is-active': compareMode === c.id }"
                @click="compareMode = c.id"
              >
                {{ c.label }}
              </button>
            </div>
            <span class="hud-divider"></span>
            <div class="hud-palettes" role="group" aria-label="伪彩调色板">
              <button
                v-for="p in palettes"
                :key="p.id"
                type="button"
                class="pal-chip"
                :class="{ 'is-active': palette === p.id }"
                :title="p.label"
                @click="palette = p.id"
              >
                <span class="pal-swatch" :style="{ background: p.swatch }"></span>
                <span>{{ p.short }}</span>
              </button>
            </div>
          </div>

          <!-- A vs B Interactive Split Curtain Handle -->
          <div
            v-if="compareMode === 'ab'"
            class="split-handle"
            :style="{ left: `${splitRatio * 100}%` }"
            title="左右拖拽对比 A/B 帧"
            @pointerdown.stop="startSplitDrag"
            @click.stop
          >
            <span class="split-knob glass3d">↔</span>
            <span class="split-lbl split-lbl--a">帧 A</span>
            <span class="split-lbl split-lbl--b">帧 B</span>
          </div>

          <!-- Floating Glass Right Colorbar -->
          <div class="colorbar glass3d" aria-label="色标范围" @click.stop @pointerdown.stop>
            <span class="cb-tick">{{ compareMode === 'diff' ? '+6.0°' : `${fieldStats.max.toFixed(0)}°` }}</span>
            <div class="colorbar-grad" :style="{ background: activeColorbarBg }"></div>
            <span class="cb-tick">{{ compareMode === 'diff' ? '0.0°' : `${fieldStats.avg.toFixed(0)}°` }}</span>
            <span class="cb-tick">{{ compareMode === 'diff' ? '-6.0°' : `${fieldStats.min.toFixed(0)}°` }}</span>
          </div>

          <!-- Hover Probe Glass Tooltip -->
          <div
            v-if="probe"
            class="probe-tip glass3d"
            :style="{ left: `${probe.tipX}px`, top: `${probe.tipY}px` }"
          >
            <strong class="probe-val">{{ compareMode === 'diff' ? `${probe.val >= 0 ? '+' : ''}${probe.val.toFixed(1)} Δ°C` : `${probe.val.toFixed(1)} °C` }}</strong>
            <span class="probe-pos">Pan {{ panOf(probe.fx) }}° · Tilt {{ tiltOf(probe.fy) }}°</span>
          </div>

          <!-- Draggable Glass Bottom Pill Toolbar -->
          <div
            class="draggable-bar glass3d"
            :style="{ left: `${barPos.x}px`, bottom: `${barPos.y}px` }"
            title="按住拖拽工具栏"
            @pointerdown.stop="startBarDrag"
            @click.stop
          >
            <button type="button" class="pill-action" @pointerdown.stop @click="toggleScan">
              <LucideIcon :name="scanning ? 'octagon-x' : 'play'" :size="13" />
              <span>{{ scanning ? '暂停扫描' : '开始扫描' }}</span>
            </button>
            <button type="button" class="pill-action" @pointerdown.stop @click="homeScan">
              <LucideIcon name="home" :size="13" />
              <span>回零</span>
            </button>
            <button
              type="button"
              class="pill-action"
              :class="{ 'is-on': laserOn }"
              @pointerdown.stop
              @click="toggleLaser"
            >
              <LucideIcon name="crosshair" :size="13" />
              <span>激光</span>
            </button>
            <button type="button" class="pill-action" @pointerdown.stop @click="resetBar">
              <span>复位</span>
            </button>
          </div>
        </div>

        <!-- Horizontal Thermal Cross-Section Profile Card -->
        <div class="hig-card profile-card">
          <div class="profile-head">
            <div class="ph-left">
              <h2 class="panel-title">水平热剖面切片</h2>
              <span class="sub-meta">Tilt {{ tiltOf(activeSliceRow) }}° · 行 y = {{ activeSliceRow }}</span>
            </div>
            <span class="sub-meta">
              {{ probe ? '跟随鼠标悬停行' : '锁定当前热点行（悬停热场可实时切换）' }}
            </span>
          </div>
          <svg class="profile-svg" viewBox="0 0 600 84" preserveAspectRatio="none" aria-label="水平温度剖面曲线">
            <defs>
              <linearGradient id="prof-grad" x1="0" y1="0" x2="0" y2="1">
                <stop offset="0%" stop-color="#ff5e22" stop-opacity="0.34" />
                <stop offset="100%" stop-color="#007aff" stop-opacity="0.02" />
              </linearGradient>
            </defs>
            <line
              x1="0"
              :y1="profileAvgY"
              x2="600"
              :y2="profileAvgY"
              stroke="rgba(120,120,128,0.45)"
              stroke-width="1"
              stroke-dasharray="4 3"
            />
            <path :d="profileAreaPath" fill="url(#prof-grad)" />
            <path :d="profileLinePath" fill="none" stroke="#ff5e22" stroke-width="2" />
          </svg>
        </div>
      </div>

      <!-- Right Sidebar: Layer Controls + Hotspots & Gimbal -->
      <aside class="map-sidebar">
        <div class="hig-card map-controls">
          <h2 class="panel-title">图层叠加与渲染</h2>

          <label class="layer-row">
            <span>热力场渲染</span>
            <span class="ios-switch">
              <input v-model="layers.heat" type="checkbox" />
              <span class="ios-switch-track"></span>
            </span>
          </label>
          <label class="layer-row">
            <span>真实等温线 (Contour)</span>
            <span class="ios-switch">
              <input v-model="layers.contour" type="checkbox" />
              <span class="ios-switch-track"></span>
            </span>
          </label>
          <label class="layer-row">
            <span>未覆盖掩码</span>
            <span class="ios-switch">
              <input v-model="layers.mask" type="checkbox" />
              <span class="ios-switch-track"></span>
            </span>
          </label>
          <label class="layer-row">
            <span>热点与冷点标</span>
            <span class="ios-switch">
              <input v-model="layers.hotspot" type="checkbox" />
              <span class="ios-switch-track"></span>
            </span>
          </label>
          <label class="layer-row">
            <span>蛇形扫描轨迹</span>
            <span class="ios-switch">
              <input v-model="layers.path" type="checkbox" />
              <span class="ios-switch-track"></span>
            </span>
          </label>

          <div class="opacity-block">
            <div class="slider-label">
              <span>热场不透明度</span>
              <strong>{{ Math.round(opacity * 100) }}%</strong>
            </div>
            <input v-model.number="opacity" type="range" min="0.25" max="1" step="0.05" class="ios-range" />
          </div>
        </div>

        <div class="hig-card hotspot-card">
          <h2 class="panel-title">热点目标与云台</h2>
          <div class="hs-list">
            <button
              v-for="hs in topHotspots"
              :key="hs.id"
              type="button"
              class="hs-row"
              :class="{ 'is-selected': targetPoint && Math.hypot(targetPoint.x - hs.x, targetPoint.y - hs.y) < 6 }"
              @click="aimAt(hs)"
            >
              <span class="hs-rank" :class="`r-${hs.id}`">#{{ hs.id }}</span>
              <div class="hs-meta">
                <span class="hs-name">{{ hs.label }}</span>
                <span class="hs-pos">Pan {{ panOf(hs.x) }}° · Tilt {{ tiltOf(hs.y) }}°</span>
              </div>
              <strong class="hs-temp">{{ hs.temp.toFixed(1) }}°</strong>
            </button>
          </div>

          <div class="gimbal-actions">
            <button type="button" class="ga-btn ga-btn--primary" @click="aimAt(topHotspots[0])">
              追踪主热源
            </button>
            <button type="button" class="ga-btn" @click="homeScan">
              云台归中
            </button>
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

const compareModes = [
  { id: 'single', label: '单帧' },
  { id: 'ab', label: 'A vs B' },
  { id: 'diff', label: '温差 Δ' },
]

const palettes = [
  { id: 'ironbow', short: 'Ironbow', label: 'FLIR Ironbow 铁红', swatch: 'linear-gradient(90deg,#1a0b4a,#9b1c6f,#f97316,#fef9c3)' },
  { id: 'inferno', short: 'Inferno', label: 'Inferno 熔岩', swatch: 'linear-gradient(90deg,#0b0426,#781c6d,#ed6925,#fcffa4)' },
  { id: 'arctic', short: 'Arctic', label: 'Arctic 极光冷暖', swatch: 'linear-gradient(90deg,#082f49,#0284c7,#a5f3fc,#ff6b35)' },
  { id: 'whitehot', short: '白热', label: 'White-Hot 红外白热', swatch: 'linear-gradient(90deg,#111827,#6b7280,#f9fafb)' },
]

const compareMode = ref('single')
const palette = ref('ironbow')
const opacity = ref(0.95)
const scanning = ref(true)
const scanProgress = ref(0.62)
const laserOn = ref(true)
const splitRatio = ref(0.52)

const layers = reactive({
  heat: true,
  contour: true,
  mask: true,
  hotspot: true,
  path: true,
})

const barPos = reactive({ x: 20, y: 16 })
const stageRef = ref(null)
const mapCanvasRef = ref(null)
const probe = ref(null)
const targetPoint = ref(null)

let dragState = null
let splitDragging = false
let rafId = null
let offscreen = null
let offCtx = null

const FW = 160
const FH = 100
const fieldA = new Float32Array(FW * FH)
const fieldB = new Float32Array(FW * FH)
const activeField = new Float32Array(FW * FH)

const fieldStats = reactive({ min: 19.2, max: 39.8, avg: 24.4 })
const hotspot = reactive({ x: 108, y: 42, temp: 39.8 })
const coldspot = reactive({ x: 20, y: 18, temp: 19.2 })

const topHotspots = computed(() => [
  { id: 1, label: '主热源（功率模块）', x: hotspot.x, y: hotspot.y, temp: hotspot.temp },
  { id: 2, label: '次热源（电感/驱动）', x: 45, y: 66, temp: tempA(45, 66) },
  { id: 3, label: '局部温升（边缘反射）', x: 128, y: 74, temp: tempA(128, 74) },
])

function panOf(x) {
  return (-45 + (x / FW) * 90).toFixed(1)
}
function tiltOf(y) {
  return (24 - (y / FH) * 48).toFixed(1)
}

const panDeg = computed(() =>
  targetPoint.value ? panOf(targetPoint.value.x) : (-45 + scanProgress.value * 90).toFixed(1),
)
const tiltDeg = computed(() =>
  targetPoint.value ? tiltOf(targetPoint.value.y) : (-16 + Math.sin(scanProgress.value * Math.PI * 6) * 20).toFixed(1),
)

const activeSliceRow = computed(() => {
  if (probe.value) return Math.max(0, Math.min(FH - 1, Math.round(probe.value.fy)))
  if (targetPoint.value) return Math.max(0, Math.min(FH - 1, Math.round(targetPoint.value.y)))
  return hotspot.y
})

const profileLinePath = computed(() => {
  const row = activeSliceRow.value
  const pts = []
  const minV = compareMode.value === 'diff' ? -6 : 18
  const maxV = compareMode.value === 'diff' ? 6 : 42
  for (let x = 0; x < FW; x += 2) {
    const v = activeField[row * FW + x]
    const px = (x / (FW - 1)) * 600
    const py = 78 - ((Math.max(minV, Math.min(maxV, v)) - minV) / (maxV - minV)) * 68
    pts.push(`${x === 0 ? 'M' : 'L'}${px.toFixed(1)},${py.toFixed(1)}`)
  }
  return pts.join(' ')
})

const profileAreaPath = computed(() => `${profileLinePath.value} L600,84 L0,84 Z`)
const profileAvgY = computed(() => {
  const minV = compareMode.value === 'diff' ? -6 : 18
  const maxV = compareMode.value === 'diff' ? 6 : 42
  const avg = compareMode.value === 'diff' ? 0 : fieldStats.avg
  return 78 - ((avg - minV) / (maxV - minV)) * 68
})

const activeColorbarBg = computed(() => {
  if (compareMode.value === 'diff') {
    return 'linear-gradient(180deg, #ef4444 0%, #f8fafc 50%, #0284c7 100%)'
  }
  if (palette.value === 'inferno') {
    return 'linear-gradient(180deg, #fcffa4 0%, #ed6925 35%, #781c6d 72%, #0b0426 100%)'
  }
  if (palette.value === 'arctic') {
    return 'linear-gradient(180deg, #ff6b35 0%, #fef08a 26%, #67e8f9 58%, #082f49 100%)'
  }
  if (palette.value === 'whitehot') {
    return 'linear-gradient(180deg, #f9fafb 0%, #9ca3af 52%, #111827 100%)'
  }
  return 'linear-gradient(180deg, #fef9c3 0%, #f97316 28%, #9b1c6f 64%, #1a0b4a 100%)'
})

function tempA(x, y) {
  const nx = x / FW
  const ny = y / FH
  const g1 = Math.exp(-(((nx - 0.67) ** 2) / 0.02 + ((ny - 0.42) ** 2) / 0.028))
  const g2 = Math.exp(-(((nx - 0.28) ** 2) / 0.036 + ((ny - 0.66) ** 2) / 0.042))
  const g3 = Math.exp(-(((nx - 0.80) ** 2) / 0.018 + ((ny - 0.74) ** 2) / 0.022))
  return 19.2 + g1 * 20.6 + g2 * 10.4 + g3 * 7.8 + Math.sin(nx * 10) * 0.35
}

function tempB(x, y) {
  const nx = x / FW
  const ny = y / FH
  const g1 = Math.exp(-(((nx - 0.54) ** 2) / 0.026 + ((ny - 0.46) ** 2) / 0.03))
  const g2 = Math.exp(-(((nx - 0.31) ** 2) / 0.038 + ((ny - 0.62) ** 2) / 0.04))
  return 19.6 + g1 * 16.4 + g2 * 11.2 + Math.cos(ny * 8) * 0.3
}

function buildFields() {
  for (let y = 0; y < FH; y += 1) {
    for (let x = 0; x < FW; x += 1) {
      const i = y * FW + x
      fieldA[i] = tempA(x, y)
      fieldB[i] = tempB(x, y)
    }
  }
}

function lerpStops(u, stops) {
  const t = Math.max(0, Math.min(1, u))
  for (let i = 0; i < stops.length - 1; i += 1) {
    const [p0, c0] = stops[i]
    const [p1, c1] = stops[i + 1]
    if (t >= p0 && t <= p1) {
      const f = (t - p0) / (p1 - p0 || 1)
      return [
        Math.round(c0[0] + (c1[0] - c0[0]) * f),
        Math.round(c0[1] + (c1[1] - c0[1]) * f),
        Math.round(c0[2] + (c1[2] - c0[2]) * f),
      ]
    }
  }
  return stops[stops.length - 1][1]
}

const PALETTE_STOPS = {
  ironbow: [
    [0, [18, 10, 56]],
    [0.25, [76, 15, 110]],
    [0.5, [185, 36, 98]],
    [0.75, [249, 115, 22]],
    [1, [254, 249, 195]],
  ],
  inferno: [
    [0, [11, 4, 38]],
    [0.3, [120, 28, 109]],
    [0.62, [237, 105, 37]],
    [1, [252, 255, 164]],
  ],
  arctic: [
    [0, [8, 47, 73]],
    [0.35, [2, 132, 199]],
    [0.65, [165, 243, 252]],
    [0.85, [254, 240, 138]],
    [1, [255, 107, 53]],
  ],
  whitehot: [
    [0, [15, 23, 42]],
    [0.5, [120, 128, 142]],
    [1, [250, 250, 252]],
  ],
}

function diffColor(d) {
  const u = Math.max(-1, Math.min(1, d / 6))
  if (u >= 0) {
    return [Math.round(248 - u * 9), Math.round(250 - u * 182), Math.round(252 - u * 184)]
  }
  const v = -u
  return [Math.round(248 - v * 246), Math.round(250 - v * 118), Math.round(252 - v * 53)]
}

function renderOffscreen() {
  if (!offscreen) {
    offscreen = document.createElement('canvas')
    offscreen.width = FW
    offscreen.height = FH
    offCtx = offscreen.getContext('2d')
  }
  const img = offCtx.createImageData(FW, FH)
  const d = img.data
  const stops = PALETTE_STOPS[palette.value] || PALETTE_STOPS.ironbow

  let minV = Infinity
  let maxV = -Infinity
  let sumV = 0
  let mx = 0
  let my = 0
  let cx = 0
  let cy = 0
  const splitX = Math.round(FW * splitRatio.value)

  for (let y = 0; y < FH; y += 1) {
    for (let x = 0; x < FW; x += 1) {
      const i = y * FW + x
      const va = fieldA[i]
      const vb = fieldB[i]
      let val = va
      let rgb

      if (compareMode.value === 'ab') {
        val = x >= splitX ? vb : va
        rgb = lerpStops((val - 18.5) / 22.5, stops)
      } else if (compareMode.value === 'diff') {
        val = va - vb
        rgb = diffColor(val)
      } else {
        rgb = lerpStops((va - 18.5) / 22.5, stops)
      }

      activeField[i] = val
      sumV += va
      if (va < minV) { minV = va; cx = x; cy = y }
      if (va > maxV) { maxV = va; mx = x; my = y }

      const idx = i * 4
      d[idx] = rgb[0]
      d[idx + 1] = rgb[1]
      d[idx + 2] = rgb[2]
      d[idx + 3] = Math.round(255 * opacity.value)
    }
  }
  offCtx.putImageData(img, 0, 0)
  fieldStats.min = minV
  fieldStats.max = maxV
  fieldStats.avg = sumV / (FW * FH)
  hotspot.x = mx
  hotspot.y = my
  hotspot.temp = maxV
  coldspot.x = cx
  coldspot.y = cy
  coldspot.temp = minV
}

function drawContours(ctx, w, h) {
  const levels = compareMode.value === 'diff' ? [-3, -1.5, 1.5, 3] : [23, 27, 31, 35]
  const sx = w / FW
  const sy = h / FH
  ctx.save()
  ctx.lineWidth = 1.1
  for (const lv of levels) {
    ctx.strokeStyle = compareMode.value === 'diff'
      ? (lv > 0 ? 'rgba(239,68,68,0.5)' : 'rgba(2,132,199,0.5)')
      : 'rgba(255,255,255,0.28)'
    ctx.beginPath()
    for (let y = 0; y < FH - 1; y += 2) {
      for (let x = 0; x < FW - 1; x += 2) {
        const tl = activeField[y * FW + x] >= lv
        const tr = activeField[y * FW + x + 1] >= lv
        const br = activeField[(y + 1) * FW + x + 1] >= lv
        const bl = activeField[(y + 1) * FW + x] >= lv
        const code = (tl ? 8 : 0) | (tr ? 4 : 0) | (br ? 2 : 0) | (bl ? 1 : 0)
        if (code === 0 || code === 15) continue
        const cx = (x + 0.5) * sx
        const cy = (y + 0.5) * sy
        if (code === 1 || code === 14) { ctx.moveTo(cx - sx, cy); ctx.lineTo(cx, cy + sy) }
        else if (code === 2 || code === 13) { ctx.moveTo(cx, cy + sy); ctx.lineTo(cx + sx, cy) }
        else if (code === 3 || code === 12) { ctx.moveTo(cx - sx, cy); ctx.lineTo(cx + sx, cy) }
        else if (code === 4 || code === 11) { ctx.moveTo(cx, cy - sy); ctx.lineTo(cx + sx, cy) }
        else if (code === 6 || code === 9) { ctx.moveTo(cx, cy - sy); ctx.lineTo(cx, cy + sy) }
        else if (code === 7 || code === 8) { ctx.moveTo(cx - sx, cy); ctx.lineTo(cx, cy - sy) }
      }
    }
    ctx.stroke()
  }
  ctx.restore()
}

function draw() {
  const canvas = mapCanvasRef.value
  const stage = stageRef.value
  if (!canvas || !stage) return
  const rect = stage.getBoundingClientRect()
  const dpr = window.devicePixelRatio || 1
  const w = Math.max(320, Math.floor(rect.width))
  const h = Math.max(300, Math.floor(rect.height))
  if (canvas.width !== w * dpr || canvas.height !== h * dpr) {
    canvas.width = w * dpr
    canvas.height = h * dpr
  }
  const ctx = canvas.getContext('2d')
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  ctx.clearRect(0, 0, w, h)

  ctx.fillStyle = '#0d111b'
  ctx.fillRect(0, 0, w, h)

  if (layers.heat && offscreen) {
    ctx.imageSmoothingEnabled = true
    ctx.drawImage(offscreen, 0, 0, w, h)
  }

  // Real marching-squares isotherm contours
  if (layers.contour) {
    drawContours(ctx, w, h)
  }

  // Subtle hatched uncovered scan mask
  if (layers.mask) {
    ctx.save()
    const mw = w * 0.13
    const mh = h * 0.2
    ctx.fillStyle = 'rgba(13, 17, 27, 0.42)'
    ctx.fillRect(0, 0, mw, mh)
    ctx.beginPath()
    ctx.rect(0, 0, mw, mh)
    ctx.clip()
    ctx.strokeStyle = 'rgba(255,255,255,0.18)'
    for (let sx = -mh; sx < mw + mh; sx += 10) {
      ctx.moveTo(sx, 0)
      ctx.lineTo(sx + mh, mh)
    }
    ctx.stroke()
    ctx.restore()
  }

  // Serpentine scan path
  if (layers.path) {
    const rows = 5
    const padX = w * 0.08
    const padY = h * 0.12
    const spanW = w - padX * 2
    const spanH = h - padY * 2
    ctx.strokeStyle = 'rgba(255,255,255,0.42)'
    ctx.lineWidth = 1.2
    ctx.setLineDash([5, 5])
    ctx.beginPath()
    for (let r = 0; r < rows; r += 1) {
      const y = padY + (r / (rows - 1)) * spanH
      const x1 = r % 2 === 0 ? padX : padX + spanW
      const x2 = r % 2 === 0 ? padX + spanW : padX
      if (r === 0) ctx.moveTo(x1, y)
      else ctx.lineTo(x1, y)
      ctx.lineTo(x2, y)
    }
    ctx.stroke()
    ctx.setLineDash([])

    const rFloat = scanProgress.value * (rows - 1)
    const rIdx = Math.min(rows - 1, Math.floor(rFloat))
    const local = rFloat - rIdx
    const yDot = padY + (rFloat / (rows - 1)) * spanH
    const xDot = rIdx % 2 === 0 ? padX + local * spanW : padX + (1 - local) * spanW
    ctx.fillStyle = '#30d158'
    ctx.beginPath()
    ctx.arc(xDot, yDot, 5.5, 0, Math.PI * 2)
    ctx.fill()
    ctx.strokeStyle = '#ffffff'
    ctx.lineWidth = 1.8
    ctx.stroke()
  }

  // Hotspot & coldspot markers
  if (layers.hotspot) {
    const hx = (hotspot.x / FW) * w
    const hy = (hotspot.y / FH) * h
    ctx.strokeStyle = '#ffffff'
    ctx.lineWidth = 1.6
    ctx.beginPath()
    ctx.arc(hx, hy, 11, 0, Math.PI * 2)
    ctx.moveTo(hx - 16, hy); ctx.lineTo(hx - 6, hy)
    ctx.moveTo(hx + 6, hy); ctx.lineTo(hx + 16, hy)
    ctx.moveTo(hx, hy - 16); ctx.lineTo(hx, hy - 6)
    ctx.moveTo(hx, hy + 6); ctx.lineTo(hx, hy + 16)
    ctx.stroke()

    const cx = (coldspot.x / FW) * w
    const cy = (coldspot.y / FH) * h
    ctx.strokeStyle = '#38bdf8'
    ctx.beginPath()
    ctx.arc(cx, cy, 7, 0, Math.PI * 2)
    ctx.stroke()
  }

  // Clicked laser aim target
  if (targetPoint.value && laserOn.value) {
    const tx = (targetPoint.value.x / FW) * w
    const ty = (targetPoint.value.y / FH) * h
    ctx.strokeStyle = '#ff3b30'
    ctx.lineWidth = 1.8
    ctx.beginPath()
    ctx.arc(tx, ty, 9, 0, Math.PI * 2)
    ctx.stroke()
    ctx.fillStyle = '#ff3b30'
    ctx.beginPath()
    ctx.arc(tx, ty, 2.6, 0, Math.PI * 2)
    ctx.fill()
  }
}

function loop() {
  if (scanning.value) {
    scanProgress.value = (scanProgress.value + 0.0012) % 1
  }
  draw()
  rafId = requestAnimationFrame(loop)
}

function onStageMove(ev) {
  if (!stageRef.value || splitDragging || dragState) return
  const rect = stageRef.value.getBoundingClientRect()
  const mx = ev.clientX - rect.left
  const my = ev.clientY - rect.top
  const fx = Math.max(0, Math.min(FW - 1, (mx / rect.width) * FW))
  const fy = Math.max(0, Math.min(FH - 1, (my / rect.height) * FH))
  const val = activeField[Math.round(fy) * FW + Math.round(fx)]
  probe.value = {
    fx,
    fy,
    val,
    tipX: Math.min(Math.max(12, mx + 14), rect.width - 148),
    tipY: Math.max(62, my - 46),
  }
}

function onStageClick(ev) {
  if (!stageRef.value || splitDragging) return
  const rect = stageRef.value.getBoundingClientRect()
  const fx = Math.max(0, Math.min(FW - 1, ((ev.clientX - rect.left) / rect.width) * FW))
  const fy = Math.max(0, Math.min(FH - 1, ((ev.clientY - rect.top) / rect.height) * FH))
  targetPoint.value = { x: fx, y: fy }
  workbenchStore.showToast(`已锁定目标 (${panOf(fx)}°, ${tiltOf(fy)}°)`)
}

function aimAt(hs) {
  targetPoint.value = { x: hs.x, y: hs.y }
  laserOn.value = true
  workbenchStore.showToast(`云台追踪：${hs.label}`)
}

function toggleScan() {
  scanning.value = !scanning.value
  workbenchStore.showToast(scanning.value ? '已继续蛇形扫描' : '已暂停扫描')
}

function toggleLaser() {
  laserOn.value = !laserOn.value
  workbenchStore.showToast(laserOn.value ? '激光瞄准已开启' : '激光瞄准已关闭')
}

function homeScan() {
  scanProgress.value = 0
  scanning.value = false
  targetPoint.value = null
  workbenchStore.showToast('云台已归中回零')
}

function resetBar() {
  barPos.x = 20
  barPos.y = 16
}

function startBarDrag(ev) {
  dragState = { startX: ev.clientX, startY: ev.clientY, origX: barPos.x, origY: barPos.y }
  window.addEventListener('pointermove', onBarDragMove)
  window.addEventListener('pointerup', stopBarDrag)
}

function onBarDragMove(ev) {
  if (!dragState || !stageRef.value) return
  const rect = stageRef.value.getBoundingClientRect()
  barPos.x = Math.max(12, Math.min(rect.width - 280, dragState.origX + (ev.clientX - dragState.startX)))
  barPos.y = Math.max(12, Math.min(rect.height - 60, dragState.origY + (dragState.startY - ev.clientY)))
}

function stopBarDrag() {
  dragState = null
  window.removeEventListener('pointermove', onBarDragMove)
  window.removeEventListener('pointerup', stopBarDrag)
}

function startSplitDrag() {
  splitDragging = true
  window.addEventListener('pointermove', onSplitMove)
  window.addEventListener('pointerup', stopSplitDrag)
}

function onSplitMove(ev) {
  if (!splitDragging || !stageRef.value) return
  const rect = stageRef.value.getBoundingClientRect()
  splitRatio.value = Math.max(0.1, Math.min(0.9, (ev.clientX - rect.left) / rect.width))
}

function stopSplitDrag() {
  splitDragging = false
  window.removeEventListener('pointermove', onSplitMove)
  window.removeEventListener('pointerup', stopSplitDrag)
}

watch([compareMode, palette, opacity, splitRatio], () => {
  renderOffscreen()
  draw()
})

watch(
  () => workbenchStore.emergencyStopSeq,
  () => {
    scanning.value = false
    laserOn.value = false
  },
)

onMounted(() => {
  buildFields()
  renderOffscreen()
  rafId = requestAnimationFrame(loop)
})

onBeforeUnmount(() => {
  stopBarDrag()
  stopSplitDrag()
  if (rafId !== null) {
    cancelAnimationFrame(rafId)
    rafId = null
  }
})
</script>

<style scoped>
.map-page {
  display: flex;
  flex-direction: column;
  gap: 14px;
}

.map-kpis {
  display: grid;
  grid-template-columns: repeat(5, minmax(0, 1fr));
  gap: 12px;
}

.map-kpi {
  padding: 13px 15px;
  display: flex;
  flex-direction: column;
  gap: 3px;
}

.kpi-label { font-size: 0.72rem; color: var(--muted); font-weight: 500; }
.kpi-val {
  font-family: var(--font-pixel);
  font-size: 1.7rem;
  font-weight: 400;
  letter-spacing: 0.02em;
  line-height: 1.05;
  color: var(--ink);
}
.kpi-val.is-hot { color: var(--ios-orange); }
.kpi-val.is-cool { color: #0ea5e9; }
.kpi-sub {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  font-size: 0.69rem;
  color: var(--muted);
}

.state-dot {
  width: 6px;
  height: 6px;
  border-radius: 50%;
  background: var(--muted);
}
.state-dot.is-live { background: var(--ios-green); }

.map-layout {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 320px;
  gap: 14px;
  align-items: stretch;
}

.map-main {
  display: flex;
  flex-direction: column;
  gap: 14px;
}

.map-stage {
  position: relative;
  height: 446px;
  padding: 0;
  overflow: hidden;
  background: #0d111b;
  cursor: crosshair;
}

.map-canvas {
  width: 100%;
  height: 100%;
  display: block;
}

.hud-top {
  position: absolute;
  top: 14px;
  left: 14px;
  display: inline-flex;
  align-items: center;
  gap: 8px;
  padding: 5px 8px;
  border-radius: 999px;
  color: #f5f5f7;
  z-index: 10;
}

.hud-seg {
  display: inline-flex;
  gap: 2px;
}

.hud-seg-btn {
  border: none;
  background: transparent;
  color: rgba(245, 245, 247, 0.72);
  font-size: 0.72rem;
  font-weight: 600;
  padding: 4px 10px;
  border-radius: 999px;
  cursor: pointer;
}

.hud-seg-btn.is-active {
  background: rgba(255, 255, 255, 0.22);
  color: #ffffff;
}

.hud-divider {
  width: 1px;
  height: 16px;
  background: rgba(255, 255, 255, 0.22);
}

.hud-palettes {
  display: inline-flex;
  gap: 4px;
}

.pal-chip {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 3px 7px;
  border-radius: 999px;
  border: 1px solid transparent;
  background: transparent;
  color: rgba(245, 245, 247, 0.8);
  font-size: 0.68rem;
  cursor: pointer;
}

.pal-chip.is-active {
  background: rgba(255, 255, 255, 0.16);
  border-color: rgba(255, 255, 255, 0.35);
  color: #ffffff;
}

.pal-swatch {
  width: 12px;
  height: 8px;
  border-radius: 3px;
}

.split-handle {
  position: absolute;
  top: 0;
  bottom: 0;
  width: 2px;
  background: rgba(255, 255, 255, 0.85);
  cursor: ew-resize;
  z-index: 9;
}

.split-knob {
  position: absolute;
  top: 50%;
  left: 50%;
  transform: translate(-50%, -50%);
  width: 28px;
  height: 28px;
  border-radius: 50%;
  display: grid;
  place-items: center;
  color: #ffffff;
  font-size: 0.85rem;
}

.split-lbl {
  position: absolute;
  bottom: 70px;
  padding: 2px 7px;
  border-radius: 999px;
  background: rgba(0, 0, 0, 0.52);
  color: #fff;
  font-size: 0.66rem;
  font-weight: 600;
  white-space: nowrap;
}
.split-lbl--a { right: 8px; }
.split-lbl--b { left: 8px; }

.colorbar {
  position: absolute;
  top: 14px;
  right: 14px;
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 5px;
  padding: 9px 7px;
  border-radius: 12px;
  color: #f5f5f7;
  z-index: 10;
}

.cb-tick {
  font-family: var(--font-pixel);
  font-size: 0.78rem;
  line-height: 1;
}

.colorbar-grad {
  width: 10px;
  height: 124px;
  border-radius: 999px;
}

.probe-tip {
  position: absolute;
  display: flex;
  flex-direction: column;
  padding: 6px 10px;
  border-radius: 10px;
  color: #f5f5f7;
  pointer-events: none;
  z-index: 11;
}

.probe-val {
  font-family: var(--font-pixel);
  font-size: 1.05rem;
  line-height: 1.1;
}

.probe-pos {
  font-size: 0.64rem;
  color: rgba(245, 245, 247, 0.75);
}

.pill-action {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  padding: 5px 11px;
  border-radius: 999px;
  border: 1px solid rgba(255, 255, 255, 0.16);
  background: rgba(255, 255, 255, 0.1);
  color: #ffffff;
  font-size: 0.74rem;
  font-weight: 600;
  cursor: pointer;
}

.pill-action:hover,
.pill-action.is-on {
  background: rgba(255, 255, 255, 0.24);
}

.profile-card {
  padding: 13px 16px;
  display: flex;
  flex-direction: column;
  gap: 6px;
}

.profile-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 8px;
}

.ph-left {
  display: inline-flex;
  align-items: center;
  gap: 8px;
}

.profile-svg {
  width: 100%;
  height: 76px;
  display: block;
}

.map-sidebar {
  display: flex;
  flex-direction: column;
  gap: 14px;
}

.map-controls,
.hotspot-card {
  padding: 16px;
  display: flex;
  flex-direction: column;
  gap: 11px;
}

.hotspot-card {
  flex: 1;
}

.panel-title {
  margin: 0;
  font-size: 0.86rem;
  font-weight: 600;
  letter-spacing: -0.01em;
}

.sub-meta {
  font-size: 0.69rem;
  color: var(--muted);
}

.layer-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  font-size: 0.78rem;
  font-weight: 500;
}

.opacity-block {
  padding-top: 8px;
  border-top: 1px solid var(--border);
  display: flex;
  flex-direction: column;
  gap: 5px;
}

.slider-label {
  display: flex;
  justify-content: space-between;
  font-size: 0.75rem;
}

.hs-list {
  display: flex;
  flex-direction: column;
  gap: 7px;
}

.hs-row {
  display: grid;
  grid-template-columns: 28px 1fr auto;
  align-items: center;
  gap: 9px;
  padding: 8px 10px;
  border-radius: 12px;
  border: 1px solid var(--border);
  background: var(--surface-muted);
  color: var(--ink);
  cursor: pointer;
  text-align: left;
  transition: border-color 150ms ease, background-color 150ms ease;
}

.hs-row:hover,
.hs-row.is-selected {
  border-color: rgba(255, 149, 0, 0.5);
  background: rgba(255, 149, 0, 0.08);
}

.hs-rank {
  width: 24px;
  height: 24px;
  border-radius: 7px;
  display: grid;
  place-items: center;
  font-family: var(--font-pixel);
  font-size: 0.9rem;
  color: #ffffff;
}
.hs-rank.r-1 { background: #ff3b30; }
.hs-rank.r-2 { background: #ff9500; }
.hs-rank.r-3 { background: #007aff; }

.hs-meta {
  display: flex;
  flex-direction: column;
  line-height: 1.25;
}

.hs-name { font-size: 0.74rem; font-weight: 600; }
.hs-pos { font-size: 0.65rem; color: var(--muted); }
.hs-temp { font-family: var(--font-pixel); font-size: 1.15rem; color: var(--ios-orange); }

.gimbal-actions {
  margin-top: auto;
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 8px;
}

.ga-btn {
  padding: 8px 10px;
  border-radius: 999px;
  border: 1px solid var(--border-strong);
  background: var(--surface-muted);
  color: var(--ink);
  font-size: 0.74rem;
  font-weight: 600;
  cursor: pointer;
}

.ga-btn--primary {
  border-color: transparent;
  background: var(--ios-blue);
  color: #ffffff;
}

@media (max-width: 1120px) {
  .map-kpis {
    grid-template-columns: repeat(2, minmax(0, 1fr));
  }
  .map-layout {
    grid-template-columns: 1fr;
  }
  .map-stage {
    height: 360px;
  }
}
</style>
