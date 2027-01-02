<template>
  <section class="map-page">
    <div class="hig-page-head">
      <div>
        <h1 class="hig-title">热场地图与双帧对比</h1>
        <p class="hig-subtitle">
          160×100 离屏热场渲染 · 等温线 / 掩码 / 热点十字 · 蛇形扫描轨迹 · 可拖拽液态玻璃工具栏
        </p>
      </div>
      <div class="ios-segmented" role="tablist" aria-label="对比模式">
        <button
          v-for="c in compareModes"
          :key="c.id"
          type="button"
          class="ios-seg-btn"
          :class="{ 'ios-seg-btn--active': compareMode === c.id }"
          @click="compareMode = c.id"
        >
          {{ c.label }}
        </button>
      </div>
    </div>

    <div class="map-layout">
      <div class="map-stage hig-card" ref="stageRef">
        <canvas ref="mapCanvasRef" class="map-canvas"></canvas>

        <div class="hud-top glass3d">
          <span class="hud-chip"><strong>MODE</strong> {{ compareLabel }}</span>
          <span class="hud-chip tabular"><strong>MAX</strong> {{ hotspot.temp.toFixed(1) }}°C</span>
          <span class="hud-chip tabular"><strong>SCAN</strong> {{ Math.round(scanProgress * 100) }}%</span>
        </div>

        <div class="colorbar glass3d" aria-label="色标范围">
          <span class="tabular">{{ compareMode === 'diff' ? '+6.0°' : '42°C' }}</span>
          <div class="colorbar-grad" :class="{ 'colorbar-grad--diff': compareMode === 'diff' }"></div>
          <span class="tabular">{{ compareMode === 'diff' ? '-6.0°' : '18°C' }}</span>
        </div>

        <div
          class="draggable-bar glass3d"
          :style="{ left: `${barPos.x}px`, bottom: `${barPos.y}px` }"
          @pointerdown="startDrag"
          title="按住拖拽工具栏"
        >
          <button type="button" class="pill-action" @pointerdown.stop @click="toggleScan">
            <LucideIcon :name="scanning ? 'octagon-x' : 'play'" :size="14" />
            <span>{{ scanning ? '暂停扫描' : '开始扫描' }}</span>
          </button>
          <button type="button" class="pill-action" @pointerdown.stop @click="homeScan">
            <LucideIcon name="home" :size="14" />
            <span>回零</span>
          </button>
          <button type="button" class="pill-action" @pointerdown.stop @click="resetBar">
            <LucideIcon name="crosshair" :size="14" />
            <span>复位</span>
          </button>
        </div>
      </div>

      <aside class="hig-card map-controls">
        <h2 class="panel-title">图层叠加</h2>

        <label class="layer-row">
          <span>热力场渲染</span>
          <span class="ios-switch">
            <input v-model="layers.heat" type="checkbox" />
            <span class="ios-switch-track"></span>
          </span>
        </label>
        <label class="layer-row">
          <span>等温线 Contour</span>
          <span class="ios-switch">
            <input v-model="layers.contour" type="checkbox" />
            <span class="ios-switch-track"></span>
          </span>
        </label>
        <label class="layer-row">
          <span>未覆盖掩码 Mask</span>
          <span class="ios-switch">
            <input v-model="layers.mask" type="checkbox" />
            <span class="ios-switch-track"></span>
          </span>
        </label>
        <label class="layer-row">
          <span>热点十字 Crosshair</span>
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
            <strong class="tabular">{{ Math.round(opacity * 100) }}%</strong>
          </div>
          <input v-model.number="opacity" type="range" min="0.25" max="1" step="0.05" class="ios-range" />
        </div>

        <div class="scan-meta">
          <div class="meta-line"><span>云台角度</span><strong class="tabular">{{ panDeg }}° / {{ tiltDeg }}°</strong></div>
          <div class="meta-line"><span>采样状态</span><strong>{{ scanning ? '扫描中 (SIM)' : '已就绪' }}</strong></div>
          <div class="meta-line"><span>热点坐标</span><strong class="tabular">({{ hotspot.x }}, {{ hotspot.y }})</strong></div>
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

const compareMode = ref('single')
const opacity = ref(0.92)
const scanning = ref(true)
const scanProgress = ref(0.64)

const layers = reactive({
  heat: true,
  contour: true,
  mask: true,
  hotspot: true,
  path: true,
})

const barPos = reactive({ x: 24, y: 18 })
const stageRef = ref(null)
const mapCanvasRef = ref(null)

let dragState = null
let rafId = null
let offscreen = null
let offCtx = null

const FW = 160
const FH = 100

const compareLabel = computed(() => compareModes.find((m) => m.id === compareMode.value)?.label ?? '单帧')
const hotspot = reactive({ x: 108, y: 42, temp: 39.4 })

const panDeg = computed(() => (-45 + (scanProgress.value * 90)).toFixed(1))
const tiltDeg = computed(() => (-18 + Math.sin(scanProgress.value * Math.PI * 6) * 24).toFixed(1))

function tempA(x, y) {
  const nx = x / FW
  const ny = y / FH
  const g1 = Math.exp(-(((nx - 0.67) ** 2) / 0.022 + ((ny - 0.42) ** 2) / 0.03))
  const g2 = Math.exp(-(((nx - 0.28) ** 2) / 0.04 + ((ny - 0.66) ** 2) / 0.045))
  return 19.5 + g1 * 19.9 + g2 * 9.2 + Math.sin(nx * 9) * 0.4
}

function tempB(x, y) {
  const nx = x / FW
  const ny = y / FH
  const g1 = Math.exp(-(((nx - 0.56) ** 2) / 0.028 + ((ny - 0.46) ** 2) / 0.032))
  const g2 = Math.exp(-(((nx - 0.30) ** 2) / 0.038 + ((ny - 0.62) ** 2) / 0.04))
  return 19.8 + g1 * 15.8 + g2 * 11.4 + Math.cos(ny * 8) * 0.35
}

function heatColor(t) {
  const u = Math.max(0, Math.min(1, t))
  if (u < 0.25) return [24, Math.round(60 + u * 500), Math.round(140 + u * 360)]
  if (u < 0.5) return [Math.round((u - 0.25) * 4 * 235), 210, Math.round(230 - (u - 0.25) * 4 * 180)]
  if (u < 0.78) return [252, Math.round(210 - (u - 0.5) * 3.5 * 140), 34]
  return [255, Math.round(70 + (u - 0.78) * 4.5 * 175), Math.round(34 + (u - 0.78) * 4.5 * 190)]
}

function diffColor(d) {
  const u = Math.max(-1, Math.min(1, d / 6))
  if (u >= 0) {
    return [Math.round(240 + u * 15), Math.round(240 - u * 180), Math.round(240 - u * 195)]
  }
  const v = -u
  return [Math.round(240 - v * 200), Math.round(240 - v * 110), Math.round(240 + v * 15)]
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

  let maxVal = -Infinity
  let mx = 0
  let my = 0

  for (let y = 0; y < FH; y += 1) {
    for (let x = 0; x < FW; x += 1) {
      const idx = (y * FW + x) * 4
      const valA = tempA(x, y)
      const valB = tempB(x, y)
      let rgb

      if (compareMode.value === 'ab') {
        const useB = x >= FW / 2
        const v = useB ? valB : valA
        rgb = heatColor((v - 18) / 24)
        if (!useB && valA > maxVal) { maxVal = valA; mx = x; my = y }
      } else if (compareMode.value === 'diff') {
        const dv = valA - valB
        rgb = diffColor(dv)
        if (Math.abs(dv) > maxVal) { maxVal = Math.abs(dv); mx = x; my = y }
      } else {
        rgb = heatColor((valA - 18) / 24)
        if (valA > maxVal) { maxVal = valA; mx = x; my = y }
      }

      d[idx] = rgb[0]
      d[idx + 1] = rgb[1]
      d[idx + 2] = rgb[2]
      d[idx + 3] = Math.round(255 * opacity.value)
    }
  }
  offCtx.putImageData(img, 0, 0)
  hotspot.x = mx
  hotspot.y = my
  hotspot.temp = compareMode.value === 'diff' ? tempA(mx, my) - tempB(mx, my) : tempA(mx, my)
}

function draw() {
  const canvas = mapCanvasRef.value
  const stage = stageRef.value
  if (!canvas || !stage) return
  const rect = stage.getBoundingClientRect()
  const dpr = window.devicePixelRatio || 1
  const w = Math.max(320, Math.floor(rect.width))
  const h = Math.max(320, Math.floor(rect.height))
  if (canvas.width !== w * dpr || canvas.height !== h * dpr) {
    canvas.width = w * dpr
    canvas.height = h * dpr
  }
  const ctx = canvas.getContext('2d')
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  ctx.clearRect(0, 0, w, h)

  ctx.fillStyle = '#0f141e'
  ctx.fillRect(0, 0, w, h)

  if (layers.heat) {
    ctx.imageSmoothingEnabled = true
    ctx.drawImage(offscreen, 0, 0, w, h)
  }

  // A/B divider
  if (compareMode.value === 'ab') {
    ctx.strokeStyle = 'rgba(255,255,255,0.85)'
    ctx.lineWidth = 2
    ctx.beginPath()
    ctx.moveTo(w / 2, 0)
    ctx.lineTo(w / 2, h)
    ctx.stroke()
  }

  // Contour lines
  if (layers.contour) {
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.28)'
    ctx.lineWidth = 1.2
    const cx = w * 0.67
    const cy = h * 0.42
    ;[46, 86, 130].forEach((r) => {
      ctx.beginPath()
      ctx.ellipse(cx, cy, r * 1.15, r * 0.85, 0, 0, Math.PI * 2)
      ctx.stroke()
    })
  }

  // Uncovered hatched mask
  if (layers.mask) {
    ctx.save()
    ctx.fillStyle = 'rgba(15, 23, 42, 0.46)'
    const mw = w * 0.14
    const mh = h * 0.22
    ctx.fillRect(0, 0, mw, mh)
    ctx.strokeStyle = 'rgba(255,255,255,0.2)'
    ctx.beginPath()
    for (let sx = -mh; sx < mw + mh; sx += 10) {
      ctx.moveTo(sx, 0)
      ctx.lineTo(sx + mh, mh)
    }
    ctx.rect(0, 0, mw, mh)
    ctx.clip()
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
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.5)'
    ctx.lineWidth = 1.5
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

    // Current scan dot
    const rFloat = scanProgress.value * (rows - 1)
    const rIdx = Math.min(rows - 1, Math.floor(rFloat))
    const local = rFloat - rIdx
    const yDot = padY + (rFloat / (rows - 1)) * spanH
    const xDot = rIdx % 2 === 0 ? padX + local * spanW : padX + (1 - local) * spanW
    ctx.fillStyle = '#30d158'
    ctx.beginPath()
    ctx.arc(xDot, yDot, 6, 0, Math.PI * 2)
    ctx.fill()
    ctx.strokeStyle = '#ffffff'
    ctx.lineWidth = 2
    ctx.stroke()
  }

  // Hotspot crosshair
  if (layers.hotspot) {
    const hx = (hotspot.x / FW) * w
    const hy = (hotspot.y / FH) * h
    ctx.strokeStyle = '#ffffff'
    ctx.lineWidth = 1.8
    ctx.beginPath()
    ctx.arc(hx, hy, 12, 0, Math.PI * 2)
    ctx.moveTo(hx - 18, hy)
    ctx.lineTo(hx - 7, hy)
    ctx.moveTo(hx + 7, hy)
    ctx.lineTo(hx + 18, hy)
    ctx.moveTo(hx, hy - 18)
    ctx.lineTo(hx, hy - 7)
    ctx.moveTo(hx, hy + 7)
    ctx.lineTo(hx, hy + 18)
    ctx.stroke()
  }
}

function loop() {
  if (scanning.value) {
    scanProgress.value = (scanProgress.value + 0.0014) % 1
  }
  draw()
  rafId = requestAnimationFrame(loop)
}

function toggleScan() {
  scanning.value = !scanning.value
  workbenchStore.showToast(scanning.value ? '已继续蛇形扫描' : '已暂停扫描')
}

function homeScan() {
  scanProgress.value = 0
  scanning.value = false
  workbenchStore.showToast('云台已回零')
}

function resetBar() {
  barPos.x = 24
  barPos.y = 18
}

function startDrag(ev) {
  dragState = {
    startX: ev.clientX,
    startY: ev.clientY,
    origX: barPos.x,
    origY: barPos.y,
  }
  window.addEventListener('pointermove', onDragMove)
  window.addEventListener('pointerup', stopDrag)
}

function onDragMove(ev) {
  if (!dragState || !stageRef.value) return
  const rect = stageRef.value.getBoundingClientRect()
  const dx = ev.clientX - dragState.startX
  const dy = dragState.startY - ev.clientY
  barPos.x = Math.max(12, Math.min(rect.width - 260, dragState.origX + dx))
  barPos.y = Math.max(12, Math.min(rect.height - 64, dragState.origY + dy))
}

function stopDrag() {
  dragState = null
  window.removeEventListener('pointermove', onDragMove)
  window.removeEventListener('pointerup', stopDrag)
}

watch([compareMode, opacity], () => {
  renderOffscreen()
  draw()
})

watch(
  () => workbenchStore.emergencyStopSeq,
  () => {
    scanning.value = false
  },
)

onMounted(() => {
  renderOffscreen()
  rafId = requestAnimationFrame(loop)
})

onBeforeUnmount(() => {
  stopDrag()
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
  gap: 16px;
}

.map-layout {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 280px;
  gap: 16px;
  align-items: start;
}

.map-stage {
  position: relative;
  height: 490px;
  padding: 0;
  overflow: hidden;
  background: #0f141e;
}

.map-canvas {
  width: 100%;
  height: 100%;
  display: block;
}

.hud-top {
  position: absolute;
  top: 16px;
  left: 16px;
  display: inline-flex;
  align-items: center;
  gap: 12px;
  padding: 8px 14px;
  border-radius: 999px;
  color: #f5f5f7;
  font-size: 0.76rem;
}

.hud-chip strong {
  font-family: var(--font-pixel);
  font-size: 0.95rem;
  font-weight: 400;
  letter-spacing: 0.04em;
  color: #7dd3fc;
  margin-right: 4px;
}

.colorbar {
  position: absolute;
  top: 16px;
  right: 16px;
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 6px;
  padding: 10px 8px;
  border-radius: 14px;
  color: #f5f5f7;
  font-size: 0.7rem;
}

.colorbar-grad {
  width: 12px;
  height: 132px;
  border-radius: 999px;
  background: linear-gradient(180deg, #fff5dc 0%, #ff5e22 28%, #f5d322 58%, #1d8cf8 100%);
}

.colorbar-grad--diff {
  background: linear-gradient(180deg, #ff3b30 0%, #f0f0f0 50%, #007aff 100%);
}

.pill-action {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  padding: 6px 12px;
  border-radius: 999px;
  border: 1px solid rgba(255, 255, 255, 0.16);
  background: rgba(255, 255, 255, 0.1);
  color: #ffffff;
  font-size: 0.78rem;
  font-weight: 600;
  cursor: pointer;
}

.pill-action:hover {
  background: rgba(255, 255, 255, 0.2);
}

.map-controls {
  display: flex;
  flex-direction: column;
  gap: 12px;
}

.panel-title {
  margin: 0 0 2px;
  font-size: 0.98rem;
  font-weight: 700;
}

.layer-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  font-size: 0.84rem;
  font-weight: 500;
}

.opacity-block {
  padding-top: 10px;
  border-top: 1px solid var(--border);
  display: flex;
  flex-direction: column;
  gap: 6px;
}

.slider-label {
  display: flex;
  justify-content: space-between;
  font-size: 0.82rem;
}

.scan-meta {
  padding-top: 10px;
  border-top: 1px solid var(--border);
  display: flex;
  flex-direction: column;
  gap: 6px;
  font-size: 0.78rem;
}

.meta-line {
  display: flex;
  justify-content: space-between;
  color: var(--ink-soft);
}

@media (max-width: 1024px) {
  .map-layout {
    grid-template-columns: 1fr;
  }
  .map-stage {
    height: 380px;
  }
}
</style>
