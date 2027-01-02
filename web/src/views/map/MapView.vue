<template>
  <section class="bench-page">
    <!-- Top Instrument Connection & Telemetry Bar -->
    <div class="hig-card conn-bar">
      <div class="conn-left">
        <select v-model="selectedPort" class="ctrl-select" aria-label="串口选择">
          <option v-for="p in ports" :key="p" :value="p">{{ p }}</option>
        </select>
        <button type="button" class="mini-btn" @click="refreshPorts">↻ 刷新</button>
        <button
          type="button"
          class="mini-btn"
          :class="connected ? 'mini-btn--ghost' : 'mini-btn--primary'"
          @click="toggleConnect"
        >
          {{ connected ? '断开' : '连接' }}
        </button>
        <button type="button" class="mini-btn mini-btn--accent" @click="initAndArm">
          ⚡ INIT &amp; ARM
        </button>
        <button type="button" class="mini-btn" title="急停或断连后重新授权" @click="reArm">
          🔓 ARM
        </button>
      </div>

      <div class="status-pills">
        <span class="sp" :class="connected ? 'is-ok' : 'is-sim'"><i></i>{{ connected ? 'ONLINE' : 'SIM' }}</span>
        <span class="sp" :class="calApplied ? 'is-ok' : ''"><i></i>CAL</span>
        <span class="sp" :class="armed ? 'is-ok' : ''"><i></i>ARM</span>
        <span class="sp" :class="pwmOn ? 'is-ok' : ''"><i></i>PWM</span>
        <button
          type="button"
          class="sp sp--warn"
          title="点击查看激光安全提示：STOP 仅撤去舵机 PWM，不会熄灭独立供电激光"
          @click="safetyOpen = !safetyOpen"
        >
          LASER
        </button>
      </div>

      <div class="readout-strip">
        <div class="ro"><span>PAN</span><strong>{{ fmtDeg(panDeg) }}</strong></div>
        <div class="ro"><span>TILT</span><strong>{{ fmtDeg(tiltDeg) }}</strong></div>
        <div class="ro"><span>IR 物温</span><strong class="is-obj">{{ irObj.toFixed(1) }}°C</strong></div>
        <div class="ro"><span>PEAK</span><strong class="is-peak">{{ irPeak.toFixed(1) }}°C</strong></div>
        <div class="ro"><span>AMB</span><strong class="is-amb">{{ irAmb.toFixed(1) }}°C</strong></div>
      </div>
    </div>

    <!-- Compact Laser Safety Notice removed from full banner -> subtle pill inside conn-bar -->
    <div v-if="safetyOpen" class="safety-strip">
      <span class="safety-tag">LASER SAFETY</span>
      <span>常亮激光头由外部电源独立供电：<strong>STOP / 超时 / 断开仅撤去舵机 PWM 并解除授权，不会熄灭激光</strong>，实物操作请保留独立物理开关并做好眼部防护。</span>
      <button type="button" class="xs-btn" style="margin-left:auto" @click="safetyOpen = false">知道了</button>
    </div>

    <!-- Main 2-Column Stage-First Layout -->
    <div class="bench-layout">
      <!-- Left Column: Spacious Primary Stage + Lower Dual Deck -->
      <div class="map-main-col">
        <div class="hig-card stage-card">
          <div class="stage-head">
            <div class="mini-seg" role="tablist">
              <button
                type="button"
                class="mini-seg-btn"
                :class="{ 'is-active': stageView === 'thermal' }"
                @click="stageView = 'thermal'"
              >
                实时红外热场
              </button>
              <button
                type="button"
                class="mini-seg-btn"
                :class="{ 'is-active': stageView === 'arena' }"
                @click="stageView = 'arena'"
              >
                光学靶场 (拖拽瞄准)
              </button>
              <button
                type="button"
                class="mini-seg-btn"
                :class="{ 'is-active': stageView === 'dual' }"
                @click="stageView = 'dual'"
              >
                双视口同屏
              </button>
            </div>

            <div class="scan-controls">
              <button
                type="button"
                class="mini-btn mini-btn--primary"
                :disabled="scanning || scanTransitioning || workbenchStore.realScanPhase !== 'IDLE'"
                @click="startThermalScan"
              >
                ▶ 7×7 红外扫描
              </button>
              <button
                type="button"
                class="mini-btn"
                :disabled="!scanning && workbenchStore.realScanPhase === 'IDLE'"
                @click="stopThermalScan(true)"
              >
                ■ 停止
              </button>
            </div>
          </div>

          <!-- Thermal Options Toolbar (Apple-style pill toggles) -->
          <div class="opt-bar">
            <button type="button" class="opt-pill" :class="{ 'is-on': opts.irOffset }" @click="opts.irOffset = !opts.irOffset">红外补偿</button>
            <button type="button" class="opt-pill" :class="{ 'is-on': opts.useMpc }" @click="opts.useMpc = !opts.useMpc">MPC 规划</button>
            <button type="button" class="opt-pill" :class="{ 'is-on': opts.contours }" @click="opts.contours = !opts.contours">等温线</button>
            <button type="button" class="opt-pill" :class="{ 'is-on': opts.pointLabels }" @click="opts.pointLabels = !opts.pointLabels">测点数值</button>
            <span class="opt-sep"></span>
            <div class="pal-group">
              <button
                v-for="p in palettes"
                :key="p.id"
                type="button"
                class="pal-btn"
                :class="{ 'is-active': palette === p.id }"
                @click="palette = p.id"
              >
                <i :style="{ background: p.swatch }"></i>{{ p.short }}
              </button>
            </div>
            <select v-model="selectedHistory" class="ctrl-select ctrl-select--sm" aria-label="历史热场记录" @change="replayHistory">
              <option value="live">当前实时帧</option>
              <option v-for="h in thermalHistory" :key="h.id" :value="h.id">{{ h.label }}</option>
            </select>
          </div>

          <!-- Viewports -->
          <div class="viewports" :class="{ 'is-dual': stageView === 'dual' }">
            <!-- 31x21 IDW Velvety Thermal Map Canvas -->
            <div v-show="stageView === 'thermal' || stageView === 'dual'" class="vp-box">
              <div class="canvas-holder" @pointermove="onThermalMove" @pointerleave="probe = null">
                <canvas ref="thermalCanvasRef" width="720" height="400" class="thermal-canvas"></canvas>

                <!-- Floating Liquid Glass HUD Pill -->
                <div class="stage-hud glass3d">
                  <span class="sh-item"><strong>GD60914F</strong> {{ isLiveThermalFrame ? '31×21 LIVE 实测' : '31×21 (SIM 演示场)' }}</span>
                  <span class="sh-dot"></span>
                  <span class="sh-item">{{ scanCount }}/49 · {{ scanning ? '扫描中' : scanCount === 49 ? '完成' : '待命' }}</span>
                </div>

                <!-- Floating Liquid Glass Colorbar -->
                <div class="cb-float glass3d" aria-label="色标范围">
                  <span>{{ Number.isFinite(tStats.max) ? `${tStats.max.toFixed(1)}°` : '—' }}</span>
                  <div class="cb-bar" :style="{ background: activeColorbarBg }"></div>
                  <span>{{ Number.isFinite(tStats.mid) ? `${tStats.mid.toFixed(1)}°` : '—' }}</span>
                  <span>{{ Number.isFinite(tStats.min) ? `${tStats.min.toFixed(1)}°` : '—' }}</span>
                </div>

                <div
                  v-if="probe"
                  class="probe-tip glass3d"
                  :style="{ left: `${probe.tipX}px`, top: `${probe.tipY}px` }"
                >
                  <strong>{{ probe.val.toFixed(1) }} °C</strong>
                  <span>u={{ probe.u.toFixed(2) }}, v={{ probe.v.toFixed(2) }}</span>
                </div>
              </div>
            </div>

            <!-- Optical Target Pad SVG (Drag to Aim) -->
            <div v-show="stageView === 'arena' || stageView === 'dual'" class="vp-box">
              <div class="vp-meta">
                <span>OPTICAL TARGET PAD · DRAG TO AIM</span>
                <span>Shift 精细 · 单击/拖曳瞄准</span>
              </div>
              <svg
                ref="arenaSvgRef"
                class="arena-svg"
                viewBox="0 0 600 360"
                @pointerdown="startArenaAim"
                @pointermove="moveArenaAim"
                @pointerup="endArenaAim"
                @pointerleave="endArenaAim"
              >
                <defs>
                  <pattern id="gMin" width="20" height="20" patternUnits="userSpaceOnUse">
                    <path d="M 20 0 L 0 0 0 20" fill="none" stroke="rgba(148,179,255,0.08)" stroke-width="1" />
                  </pattern>
                  <pattern id="gMaj" width="80" height="80" patternUnits="userSpaceOnUse">
                    <rect width="80" height="80" fill="url(#gMin)" />
                    <path d="M 80 0 L 0 0 0 80" fill="none" stroke="rgba(148,179,255,0.18)" stroke-width="1" />
                  </pattern>
                  <radialGradient id="lgGlow" cx="50%" cy="50%" r="50%">
                    <stop offset="0%" stop-color="#ff5e7e" stop-opacity="0.95" />
                    <stop offset="40%" stop-color="#ff3358" stop-opacity="0.4" />
                    <stop offset="100%" stop-color="#ff3358" stop-opacity="0" />
                  </radialGradient>
                </defs>
                <rect x="0" y="0" width="600" height="360" fill="#0b1322" />
                <rect x="36" y="24" width="528" height="312" fill="url(#gMaj)" stroke="rgba(148,179,255,0.25)" />
                <text x="300" y="16" text-anchor="middle" fill="#6b83ad" font-size="10" font-family="monospace">▲ 远边 FAR（抬头）</text>
                <text x="300" y="350" text-anchor="middle" fill="#6b83ad" font-size="10" font-family="monospace">▼ 近边 NEAR（低头）</text>

                <!-- Recorded calibration polygon -->
                <polygon
                  v-if="recordedPoly"
                  :points="recordedPoly"
                  fill="rgba(0,122,255,0.08)"
                  stroke="rgba(56,189,248,0.65)"
                  stroke-width="1.4"
                  stroke-dasharray="4 3"
                />

                <!-- 4+1 Control points -->
                <g v-for="cp in controlPoints" :key="cp.key">
                  <circle
                    :cx="36 + cp.u * 528"
                    :cy="24 + cp.v * 312"
                    r="6"
                    :fill="cp.recorded ? '#30d158' : 'rgba(148,179,255,0.22)'"
                    stroke="#ffffff"
                    stroke-width="1.3"
                  />
                  <text
                    :x="36 + cp.u * 528"
                    :y="24 + cp.v * 312 - 10"
                    text-anchor="middle"
                    fill="#cbd5e1"
                    font-size="9.5"
                    font-family="sans-serif"
                  >
                    {{ cp.badge }}
                  </text>
                </g>

                <!-- Validation points -->
                <g v-for="vp in validationPoints" :key="vp.id">
                  <rect
                    :x="36 + vp.u * 528 - 4.5"
                    :y="24 + vp.v * 312 - 4.5"
                    width="9"
                    height="9"
                    fill="#ff9f0a"
                    stroke="#ffffff"
                    stroke-width="1.2"
                  />
                </g>

                <!-- Live laser spot -->
                <circle :cx="laserX" :cy="laserY" r="18" fill="url(#lgGlow)" />
                <circle :cx="laserX" :cy="laserY" r="4" fill="#ff3358" stroke="#ffffff" stroke-width="1.4" />
              </svg>
            </div>
          </div>
        </div>

        <!-- Lower Dual Deck: Quick Demo / SQLite History + Serial Terminal -->
        <div class="lower-deck">
          <div class="hig-card deck-card">
            <div class="deck-head">
              <div class="mini-seg" role="tablist">
                <button
                  type="button"
                  class="mini-seg-btn"
                  :class="{ 'is-active': deckTab === 'quick' }"
                  @click="deckTab = 'quick'"
                >
                  快捷演示与调速
                </button>
                <button
                  type="button"
                  class="mini-seg-btn"
                  :class="{ 'is-active': deckTab === 'history' }"
                  @click="deckTab = 'history'"
                >
                  SQLite 版本库
                </button>
              </div>
              <button v-if="deckTab === 'history'" type="button" class="xs-btn" @click="refreshHistory">刷新</button>
            </div>

            <div v-if="deckTab === 'quick'" class="deck-pane">
              <div class="quick-grid">
                <button type="button" class="xs-btn" @click="goHome">⌂ HOME</button>
                <button type="button" class="xs-btn xs-btn--primary" @click="drawSquare">□ 画正方形 1 圈</button>
                <button type="button" class="xs-btn" @click="fivePointCheck">◈ 五点校验</button>
                <button type="button" class="xs-btn" @click="startThermalScan">▦ 7×7 扫描</button>
              </div>
              <div class="speed-box">
                <div class="speed-head">
                  <span>梯形参考角速度</span>
                  <strong>{{ speedDegS }} °/s</strong>
                </div>
                <input v-model.number="speedDegS" type="range" min="20" max="120" step="5" class="ios-range" />
                <button type="button" class="xs-btn btn-block" @click="applySpeed">应用 SQSPEED</button>
              </div>
            </div>

            <div v-else class="hist-list">
              <div v-for="v in calVersions" :key="v.id" class="hist-item" :class="{ 'is-active': v.active }">
                <div class="hist-meta">
                  <strong>#{{ v.id }} · {{ v.name }}</strong>
                  <span>RMSE {{ v.rmse }}mm · {{ v.time }}</span>
                </div>
                <button type="button" class="xs-btn" @click="activateVersion(v)">
                  {{ v.active ? '已激活' : '激活' }}
                </button>
              </div>
            </div>
          </div>

          <div class="term-card">
            <div class="term-head">
              <div class="term-dots" aria-hidden="true">
                <i class="td-r"></i><i class="td-y"></i><i class="td-g"></i>
                <span class="term-title">SERIAL · 115200 8N1</span>
              </div>
              <span class="term-count">{{ termLogs.length }} 行</span>
            </div>
            <div ref="termBodyRef" class="term-body">
              <div v-for="(line, i) in termLogs" :key="i" class="term-line" :class="lineClass(line)">{{ line }}</div>
            </div>
            <form class="term-form" @submit.prevent="sendRawCmd">
              <input v-model="rawCmd" class="raw-inp" placeholder="输入指令：STATUS / HOME / SQSPEED 95" />
              <button type="submit" class="xs-btn xs-btn--primary">发送</button>
            </form>
          </div>
        </div>
      </div>

      <!-- Right Column (340px): 2-Step Calibration & Aiming Wizard -->
      <aside class="hig-card wizard-card">
        <div class="mini-seg seg-full" role="tablist">
          <button
            type="button"
            class="mini-seg-btn"
            :class="{ 'is-active': step === 1 }"
            @click="step = 1"
          >
            01 瞄准与 4+1 标定
          </button>
          <button
            type="button"
            class="mini-seg-btn"
            :class="{ 'is-active': step === 2 }"
            @click="step = 2"
          >
            02 验收与入库
          </button>
        </div>

        <!-- Step 1 -->
        <div v-if="step === 1" class="step-pane">
          <!-- IR-Laser Offset -->
          <div class="sub-box">
            <div class="sub-box-head">
              <span class="sub-title">红外-激光视差补偿</span>
              <span class="sub-meta">Δpan {{ irOffset.pan.toFixed(2) }}° · Δtilt {{ irOffset.tilt.toFixed(2) }}°</span>
            </div>
            <div class="btn-row-4">
              <button type="button" class="xs-btn" @click="markLaserRef">① 记激光</button>
              <button type="button" class="xs-btn" @click="markPeakRef">② 记峰值</button>
              <button type="button" class="xs-btn xs-btn--accent" @click="applyIrOffset">③ 应用</button>
              <button type="button" class="xs-btn" @click="irPeak = irObj">清峰值</button>
            </div>
          </div>

          <!-- Virtual Joystick + Speed Modes -->
          <div class="joy-dock">
            <div
              ref="joyPadRef"
              class="joy-pad"
              title="按住拖动控制云台连续转动，松手即停"
              @pointerdown="startJoy"
            >
              <div class="joy-ring"></div>
              <span class="joy-dir j-n">远/抬</span>
              <span class="joy-dir j-s">近/压</span>
              <span class="joy-dir j-w">左</span>
              <span class="joy-dir j-e">右</span>
              <div
                class="joy-knob"
                :style="{ transform: `translate(${joyOffset.x}px, ${joyOffset.y}px)` }"
              ></div>
            </div>
            <div class="joy-side">
              <span class="sub-title">瞄准速度档位</span>
              <button
                v-for="m in speedModes"
                :key="m.scale"
                type="button"
                class="spd-btn"
                :class="{ 'is-active': joyScale === m.scale }"
                @click="joyScale = m.scale"
              >
                {{ m.label }}
              </button>
              <button type="button" class="xs-btn xs-btn--primary" @click="goHome">⌂ 回原点 HOME</button>
            </div>
          </div>

          <!-- Clockwise 4+1 Point Homography Calibration -->
          <div class="sub-box">
            <div class="sub-box-head">
              <span class="sub-title">顺时针 4 角点 + 中心点</span>
              <span class="sub-meta">按 空格 录点</span>
            </div>
            <div class="cp-grid">
              <div
                v-for="(cp, i) in controlPoints"
                :key="cp.key"
                class="cp-chip"
                :class="{ 'is-done': cp.recorded, 'is-next': nextCpIndex === i }"
                @click="selectAndRecordHint(i)"
              >
                <span class="cp-k">{{ cp.badge }}</span>
                <span class="cp-v">{{ cp.recorded ? `${cp.pan.toFixed(0)}°/${cp.tilt.toFixed(0)}°` : '待录' }}</span>
              </div>
            </div>
            <button type="button" class="xs-btn xs-btn--primary btn-block" @click="recordNextPoint">
              ● 记录当前点（{{ nextCpLabel }}）
            </button>
            <div class="btn-row-2">
              <button type="button" class="xs-btn xs-btn--accent" @click="applyHomography">✓ 下发单应标定</button>
              <button type="button" class="xs-btn" @click="drawSquare">□ 立即画正方形</button>
            </div>
            <div class="fit-note">
              {{ recordedCount >= 4 ? `已录 ${recordedCount}/5 点 · 3×3 单应矩阵就绪（SQHOMOG）` : '录满 4 角点自动求解 3×3 射线单应矩阵' }}
            </div>
          </div>
        </div>

        <!-- Step 2: Validation & Save -->
        <div v-else class="step-pane">
          <div class="sub-box">
            <span class="sub-title">2 个独立验证点验收</span>
            <div v-for="vp in validationPoints" :key="vp.id" class="vp-row">
              <span class="vp-name">{{ vp.label }}</span>
              <button type="button" class="xs-btn" @click="gotoValidation(vp)">前往</button>
              <input v-model.number="vp.errMm" type="number" min="0" max="200" step="1" class="vp-inp" />
              <span class="sub-meta">mm</span>
            </div>
          </div>

          <label class="chk-row">
            <input v-model="clearanceVerified" type="checkbox" />
            <span>已现场确认机械限位与运动包络无干涉（<code>clearance_verified=true</code>）</span>
          </label>

          <div class="btn-row-2">
            <button type="button" class="xs-btn" @click="calcValidation">计算误差</button>
            <button type="button" class="xs-btn xs-btn--accent" @click="saveCalibration">保存并激活 cal_id</button>
          </div>
          <button type="button" class="xs-btn btn-block" @click="exportJson">导出标定 JSON</button>

          <div class="fit-note" :class="valResult.pass ? 'is-ok' : ''">
            {{ valResult.text }}
          </div>
        </div>
      </aside>
    </div>
  </section>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue'
import { parseThermalScanState, createScanLifecycleController } from './thermalScanHelpers.js'
import {
  aimGimbal,
  applyGimbalHomography,
  armGimbal,
  buildWsUrl,
  checkGimbalCorners,
  connectGimbal,
  disconnectGimbal,
  drawGimbalSquare,
  fetchCalibrationVersions,
  fetchGimbalPorts,
  fetchGimbalStatus,
  fetchThermalHistory,
  fetchThermalHistoryItem,
  fetchThermalState,
  homeGimbal,
  initGimbal,
  jogGimbal,
  sendGimbalRaw,
  setGimbalIrOffset,
  setGimbalSpeed,
  solveCalibrationHomography,
  startThermalScanApi,
  stopThermalScanApi,
} from '../../api/telemetryClient.js'
import { workbenchStore } from '../../stores/workbenchStore.js'

const step = ref(1)
const stageView = ref('thermal')
const deckTab = ref('quick')
const safetyOpen = ref(true)

const ports = ref(['COM6 (SIM)', 'COM3 (SIM)'])
const selectedPort = ref('COM6 (SIM)')
const realConnected = ref(false)
const simConnected = ref(false)
const connected = computed(() =>
  workbenchStore.backendOnline ? realConnected.value : simConnected.value,
)
const calApplied = ref(false)
const armed = ref(false)
const pwmOn = ref(false)

const panDeg = ref(0)
const tiltDeg = ref(0)
const irObj = ref(26.4)
const irPeak = ref(38.9)
const irAmb = ref(23.1)
const irOffset = reactive({ pan: -1.0, tilt: 0.3 })
let laserRef = null
let peakRef = null

const joyPadRef = ref(null)
const joyOffset = reactive({ x: 0, y: 0 })
const joyScale = ref(1.5)
let joyDragging = false

const speedModes = [
  { scale: 0.5, label: '精细微调 (0.5×)' },
  { scale: 1.5, label: '标准跟手 (1.5×)' },
  { scale: 3.2, label: '快速大范围 (3.2×)' },
]
const speedDegS = ref(95)

const controlPoints = reactive([
  { key: 'TL', badge: '① TL', label: '① 远左 TL', u: 0.1, v: 0.12, pan: -28, tilt: 16, recorded: true },
  { key: 'TR', badge: '② TR', label: '② 远右 TR', u: 0.9, v: 0.12, pan: 28, tilt: 16, recorded: true },
  { key: 'BR', badge: '③ BR', label: '③ 近右 BR', u: 0.9, v: 0.88, pan: 28, tilt: -16, recorded: true },
  { key: 'BL', badge: '④ BL', label: '④ 近左 BL', u: 0.1, v: 0.88, pan: -28, tilt: -16, recorded: true },
  { key: 'C', badge: '⑤ C', label: '⑤ 中心 C', u: 0.5, v: 0.5, pan: 0, tilt: 0, recorded: false },
])

const validationPoints = reactive([
  { id: 'V1', label: '验证点 V1', u: 0.3, v: 0.34, pan: -14, tilt: 8, errMm: 12 },
  { id: 'V2', label: '验证点 V2', u: 0.72, v: 0.68, pan: 16, tilt: -10, errMm: 18 },
])

const clearanceVerified = ref(false)
const valResult = reactive({ pass: false, rmse: null, text: '待计算：请填写全部验证点误差（阈值 RMSE ≤ 35 mm 且单点 ≤ 50 mm）' })

const opts = reactive({
  irOffset: true,
  useMpc: false,
  contours: true,
  pointLabels: false,
})

const palettes = [
  { id: 'ironbow', short: 'Ironbow', swatch: 'linear-gradient(90deg,#1a0b4a,#9b1c6f,#f97316,#fef9c3)' },
  { id: 'inferno', short: 'Inferno', swatch: 'linear-gradient(90deg,#0b0426,#781c6d,#ed6925,#fcffa4)' },
  { id: 'arctic', short: 'Arctic', swatch: 'linear-gradient(90deg,#082f49,#0284c7,#a5f3fc,#ff6b35)' },
  { id: 'whitehot', short: '白热', swatch: 'linear-gradient(90deg,#111827,#6b7280,#f9fafb)' },
]
const palette = ref('ironbow')

const thermalHistory = ref([
  { id: 'h1', label: '15:20 · 功率模块基线' },
  { id: 'h2', label: '14:48 · 温升复测 #2' },
])
const selectedHistory = ref('live')

const calVersions = ref([
  { id: 3, name: 'desktop_v3', rmse: 14.2, time: '14:30', active: true },
  { id: 2, name: 'bench_4pt', rmse: 21.8, time: '12:10', active: false },
])

const rawCmd = ref('')
const termBodyRef = ref(null)
const termLogs = ref([
  '[INFO] Thermo_Owl Calibration & Thermal-Scan Workbench ready (SIM fallback).',
  '[TX] STATUS',
  '[RX] OK PAN=+0.0 TILT=+0.0 CAL=HOMOG ARM=1 PWM=1 IR=26.4 AMB=23.1',
])

const thermalCanvasRef = ref(null)
const arenaSvgRef = ref(null)
const scanning = ref(false)
const scanCount = ref(49)
const probe = ref(null)
const isRealHardware = computed(() => workbenchStore.backendOnline && realConnected.value)
const solvedHomography = ref(null)
const activeCalId = ref(null)
const isLiveThermalFrame = ref(false)
const scanTransitioning = computed(() =>
  workbenchStore.realScanPhase === 'STARTING' || workbenchStore.realScanPhase === 'STOPPING',
)
const scanLifecycle = workbenchStore._scanLifecycle || (workbenchStore._scanLifecycle = createScanLifecycleController({
  getPhase: () => workbenchStore.realScanPhase,
  setPhase: (p) => { workbenchStore.realScanPhase = p },
  startApi: (payload) => startThermalScanApi(payload, { timeoutMs: 4000 }),
  stopApi: () => stopThermalScanApi({ timeoutMs: 2500 }),
}))
let scanTimer = null
let scanPollTimer = null
let scanPollGen = 0
let statusPollTimer = null
let gimbalWs = null
let gimbalHbTimer = null
let gimbalWsReconnectTimer = null
let latestGimbalStatus = null
let logsHydrated = false
let mapUnmounted = false
let arenaDragging = false
let lastMotionCallAt = 0

const GW = 31
const GH = 21
const grid = new Float32Array(GW * GH)
const tStats = reactive({ min: 20.4, max: 39.2, mid: 29.8 })

const nextCpIndex = computed(() => controlPoints.findIndex((c) => !c.recorded))
const recordedCount = computed(() => controlPoints.filter((c) => c.recorded).length)
const nextCpLabel = computed(() =>
  nextCpIndex.value >= 0 ? controlPoints[nextCpIndex.value].label : '已完成 5/5 点',
)

const recordedPoly = computed(() => {
  const corners = controlPoints.slice(0, 4)
  if (!corners.every((c) => c.recorded)) return ''
  return corners.map((c) => `${36 + c.u * 528},${24 + c.v * 312}`).join(' ')
})

const laserX = computed(() => 36 + ((panDeg.value + 45) / 90) * 528)
const laserY = computed(() => 24 + ((24 - tiltDeg.value) / 48) * 312)

const activeColorbarBg = computed(() => {
  if (palette.value === 'inferno') return 'linear-gradient(180deg,#fcffa4,#ed6925,#781c6d,#0b0426)'
  if (palette.value === 'arctic') return 'linear-gradient(180deg,#ff6b35,#fef08a,#67e8f9,#082f49)'
  if (palette.value === 'whitehot') return 'linear-gradient(180deg,#f9fafb,#9ca3af,#111827)'
  return 'linear-gradient(180deg,#fef9c3,#f97316,#9b1c6f,#1a0b4a)'
})

function fmtDeg(v) {
  return `${v >= 0 ? '+' : ''}${Number(v).toFixed(1)}°`
}

function logTerm(msg) {
  termLogs.value.push(msg)
  if (termLogs.value.length > 60) termLogs.value.shift()
  nextTick(() => {
    if (termBodyRef.value) termBodyRef.value.scrollTop = termBodyRef.value.scrollHeight
  })
}

function sampleField(u, v, shift = 0) {
  const g1 = Math.exp(-(((u - (0.68 + shift)) ** 2) / 0.028 + ((v - 0.38) ** 2) / 0.04))
  const g2 = Math.exp(-(((u - 0.28) ** 2) / 0.045 + ((v - 0.66) ** 2) / 0.05))
  return 20.4 + g1 * 18.8 + g2 * 9.4 + Math.sin(u * 8) * 0.3
}

function buildGrid(limit = 49, shift = 0) {
  if (limit <= 0) {
    grid.fill(NaN)
    tStats.min = NaN
    tStats.max = NaN
    tStats.mid = NaN
    return
  }
  let minV = Infinity
  let maxV = -Infinity
  const ratio = Math.max(0, Math.min(1, limit / 49))
  for (let y = 0; y < GH; y += 1) {
    for (let x = 0; x < GW; x += 1) {
      const idx = y * GW + x
      const rowRatio = (y * GW + x) / (GW * GH)
      if (rowRatio <= ratio) {
        const val = sampleField(x / (GW - 1), y / (GH - 1), shift)
        grid[idx] = val
        if (val < minV) minV = val
        if (val > maxV) maxV = val
      } else {
        grid[idx] = NaN
      }
    }
  }
  if (Number.isFinite(minV)) {
    tStats.min = minV
    tStats.max = maxV
    tStats.mid = (minV + maxV) / 2
  }
}

const PALETTE_STOPS = {
  ironbow: [[0, [18, 10, 56]], [0.25, [76, 15, 110]], [0.5, [185, 36, 98]], [0.75, [249, 115, 22]], [1, [254, 249, 195]]],
  inferno: [[0, [11, 4, 38]], [0.3, [120, 28, 109]], [0.62, [237, 105, 37]], [1, [252, 255, 164]]],
  arctic: [[0, [8, 47, 73]], [0.35, [2, 132, 199]], [0.65, [165, 243, 252]], [0.85, [254, 240, 138]], [1, [255, 107, 53]]],
  whitehot: [[0, [15, 23, 42]], [0.5, [120, 128, 142]], [1, [250, 250, 252]]],
}

function lerpColor(u) {
  const stops = PALETTE_STOPS[palette.value] || PALETTE_STOPS.ironbow
  const t = Math.max(0, Math.min(1, u))
  for (let i = 0; i < stops.length - 1; i += 1) {
    const [p0, c0] = stops[i]
    const [p1, c1] = stops[i + 1]
    if (t >= p0 && t <= p1) {
      const f = (t - p0) / (p1 - p0 || 1)
      return `rgb(${Math.round(c0[0] + (c1[0] - c0[0]) * f)},${Math.round(c0[1] + (c1[1] - c0[1]) * f)},${Math.round(c0[2] + (c1[2] - c0[2]) * f)})`
    }
  }
  return '#fef9c3'
}

function lineClass(line) {
  if (line.includes('[ESTOP]')) return 'tl-err'
  if (line.includes('[TX]')) return 'tl-tx'
  if (line.includes('[RX]')) return 'tl-rx'
  if (line.includes('[CAL]')) return 'tl-cal'
  return ''
}

let offThermal = null
let offThermalCtx = null

function lerpRgb(u) {
  const stops = PALETTE_STOPS[palette.value] || PALETTE_STOPS.ironbow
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
  return [254, 249, 195]
}

function drawThermal() {
  const canvas = thermalCanvasRef.value
  if (!canvas) return
  if (!offThermal) {
    offThermal = document.createElement('canvas')
    offThermal.width = GW
    offThermal.height = GH
    offThermalCtx = offThermal.getContext('2d')
  }

  const ctx = canvas.getContext('2d')
  const w = canvas.width
  const h = canvas.height
  ctx.fillStyle = '#090e1a'
  ctx.fillRect(0, 0, w, h)

  const span = Math.max(1, tStats.max - tStats.min)
  const img = offThermalCtx.createImageData(GW, GH)
  const d = img.data

  for (let y = 0; y < GH; y += 1) {
    for (let x = 0; x < GW; x += 1) {
      const v = grid[y * GW + x]
      const i = (y * GW + x) * 4
      if (Number.isNaN(v)) {
        d[i] = 9
        d[i + 1] = 14
        d[i + 2] = 26
        d[i + 3] = 255
      } else {
        const rgb = lerpRgb((v - tStats.min) / span)
        d[i] = rgb[0]
        d[i + 1] = rgb[1]
        d[i + 2] = rgb[2]
        d[i + 3] = 255
      }
    }
  }
  offThermalCtx.putImageData(img, 0, 0)

  // Velvety high-quality bilinear upscale
  ctx.imageSmoothingEnabled = true
  ctx.imageSmoothingQuality = 'high'
  ctx.drawImage(offThermal, 0, 0, w, h)

  const cw = w / GW
  const ch = h / GH

  // Real Marching-Squares diagonal isotherm contours
  if (opts.contours) {
    const levels = [tStats.min + span * 0.32, tStats.min + span * 0.56, tStats.min + span * 0.8]
    ctx.save()
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.32)'
    ctx.lineWidth = 1.25
    for (const lv of levels) {
      ctx.beginPath()
      for (let y = 0; y < GH - 1; y += 1) {
        for (let x = 0; x < GW - 1; x += 1) {
          const a = grid[y * GW + x]
          const b = grid[y * GW + x + 1]
          const c = grid[(y + 1) * GW + x + 1]
          const dd = grid[(y + 1) * GW + x]
          if (Number.isNaN(a) || Number.isNaN(b) || Number.isNaN(c) || Number.isNaN(dd)) continue
          const code = (a >= lv ? 8 : 0) | (b >= lv ? 4 : 0) | (c >= lv ? 2 : 0) | (dd >= lv ? 1 : 0)
          if (code === 0 || code === 15) continue
          const cx = (x + 0.5) * cw
          const cy = (y + 0.5) * ch
          if (code === 1 || code === 14) { ctx.moveTo(cx - cw * 0.5, cy); ctx.lineTo(cx, cy + ch * 0.5) }
          else if (code === 2 || code === 13) { ctx.moveTo(cx, cy + ch * 0.5); ctx.lineTo(cx + cw * 0.5, cy) }
          else if (code === 3 || code === 12) { ctx.moveTo(cx - cw * 0.5, cy); ctx.lineTo(cx + cw * 0.5, cy) }
          else if (code === 4 || code === 11) { ctx.moveTo(cx, cy - ch * 0.5); ctx.lineTo(cx + cw * 0.5, cy) }
          else if (code === 5) {
            const avg = (a + b + c + dd) * 0.25
            if (avg >= lv) {
              ctx.moveTo(cx - cw * 0.5, cy); ctx.lineTo(cx, cy - ch * 0.5)
              ctx.moveTo(cx, cy + ch * 0.5); ctx.lineTo(cx + cw * 0.5, cy)
            } else {
              ctx.moveTo(cx - cw * 0.5, cy); ctx.lineTo(cx, cy + ch * 0.5)
              ctx.moveTo(cx, cy - ch * 0.5); ctx.lineTo(cx + cw * 0.5, cy)
            }
          }
          else if (code === 6 || code === 9) { ctx.moveTo(cx, cy - ch * 0.5); ctx.lineTo(cx, cy + ch * 0.5) }
          else if (code === 7 || code === 8) { ctx.moveTo(cx - cw * 0.5, cy); ctx.lineTo(cx, cy - ch * 0.5) }
          else if (code === 10) {
            const avg = (a + b + c + dd) * 0.25
            if (avg >= lv) {
              ctx.moveTo(cx - cw * 0.5, cy); ctx.lineTo(cx, cy + ch * 0.5)
              ctx.moveTo(cx, cy - ch * 0.5); ctx.lineTo(cx + cw * 0.5, cy)
            } else {
              ctx.moveTo(cx - cw * 0.5, cy); ctx.lineTo(cx, cy - ch * 0.5)
              ctx.moveTo(cx, cy + ch * 0.5); ctx.lineTo(cx + cw * 0.5, cy)
            }
          }
        }
      }
      ctx.stroke()
    }
    ctx.restore()
  }

  // Soft rounded 7x7 measured point pills
  if (opts.pointLabels) {
    ctx.font = '600 10px "MiSans", sans-serif'
    ctx.textAlign = 'center'
    ctx.textBaseline = 'middle'
    for (let gy = 0; gy < 7; gy += 1) {
      for (let gx = 0; gx < 7; gx += 1) {
        const ix = Math.round((gx / 6) * (GW - 1))
        const iy = Math.round((gy / 6) * (GH - 1))
        const v = grid[iy * GW + ix]
        if (Number.isNaN(v)) continue
        const px = (ix + 0.5) * cw
        const py = (iy + 0.5) * ch
        ctx.fillStyle = 'rgba(10, 14, 24, 0.55)'
        ctx.beginPath()
        ctx.roundRect(px - 16, py - 8, 32, 16, 8)
        ctx.fill()
        ctx.fillStyle = '#ffffff'
        ctx.fillText(v.toFixed(0), px, py + 0.5)
      }
    }
  }
}

function onThermalMove(ev) {
  const canvas = thermalCanvasRef.value
  if (!canvas) return
  const rect = canvas.getBoundingClientRect()
  const u = Math.max(0, Math.min(1, (ev.clientX - rect.left) / rect.width))
  const v = Math.max(0, Math.min(1, (ev.clientY - rect.top) / rect.height))
  const gx = Math.round(u * (GW - 1))
  const gy = Math.round(v * (GH - 1))
  const val = grid[gy * GW + gx]
  if (Number.isNaN(val)) {
    probe.value = null
    return
  }
  probe.value = {
    u,
    v,
    val,
    tipX: Math.min(Math.max(8, ev.clientX - rect.left + 12), rect.width - 122),
    tipY: Math.max(8, ev.clientY - rect.top - 42),
  }
}

function normalizePortList(rawPorts) {
  if (!Array.isArray(rawPorts)) return []
  return rawPorts
    .map((p) => (typeof p === 'string' ? p : p?.device || p?.port || ''))
    .filter(Boolean)
}

function applyRealGimbalStatus(st) {
  if (!st || typeof st !== 'object') return
  latestGimbalStatus = st
  realConnected.value = Boolean(st.connected)
  if (typeof st.port === 'string' && st.port) selectedPort.value = st.port
  if (typeof st.calibrated === 'boolean' || typeof st.cal_applied === 'boolean') {
    calApplied.value = Boolean(st.calibrated ?? st.cal_applied)
  }
  if (typeof st.armed === 'boolean') armed.value = st.armed
  if (typeof st.pwm === 'boolean' || typeof st.pwm_on === 'boolean') {
    pwmOn.value = Boolean(st.pwm ?? st.pwm_on)
  }
  if (typeof st.pan_deg === 'number') panDeg.value = st.pan_deg
  if (typeof st.tilt_deg === 'number') tiltDeg.value = st.tilt_deg
  const obj = typeof st.t_obj_c === 'number' ? st.t_obj_c : (typeof st.ir_obj_c === 'number' ? st.ir_obj_c : null)
  if (obj !== null) {
    irObj.value = obj
    if (obj > irPeak.value) irPeak.value = obj
  }
  const amb = typeof st.t_amb_c === 'number' ? st.t_amb_c : (typeof st.ir_amb_c === 'number' ? st.ir_amb_c : null)
  if (amb !== null) irAmb.value = amb
  if (typeof st.ir_offset_pan_deg === 'number') irOffset.pan = st.ir_offset_pan_deg
  if (typeof st.ir_offset_tilt_deg === 'number') irOffset.tilt = st.ir_offset_tilt_deg
}

function disconnectGimbalWs() {
  if (gimbalWsReconnectTimer) {
    clearTimeout(gimbalWsReconnectTimer)
    gimbalWsReconnectTimer = null
  }
  if (gimbalHbTimer) {
    clearInterval(gimbalHbTimer)
    gimbalHbTimer = null
  }
  if (gimbalWs) {
    const prev = gimbalWs
    gimbalWs = null
    prev.onclose = null
    prev.close()
  }
}

function connectGimbalWs({ forceSwap = false } = {}) {
  if (mapUnmounted || !workbenchStore.backendOnline) return
  if (
    !forceSwap &&
    gimbalWs &&
    (gimbalWs.readyState === WebSocket.OPEN || gimbalWs.readyState === WebSocket.CONNECTING)
  ) {
    return
  }
  if (gimbalWsReconnectTimer) {
    clearTimeout(gimbalWsReconnectTimer)
    gimbalWsReconnectTimer = null
  }
  const prevSock = gimbalWs
  const meta = typeof document !== 'undefined' ? document.querySelector('meta[name="thermo-token"]') : null
  const token = meta ? meta.getAttribute('content') || '' : ''
  let sock = null
  try {
    sock = new WebSocket(buildWsUrl('/api/v1/ws/gimbal', token ? { token } : {}))
  } catch {
    return
  }
  gimbalWs = sock
  sock.onopen = () => {
    if (gimbalWs !== sock) {
      sock.close()
      return
    }
    // Make-before-break: close the old socket only after the new lease is registered
    // so the server's _active_ws_ids never drops to 0 and triggers client_disconnected STOP.
    if (prevSock && prevSock !== sock) {
      prevSock.onclose = null
      prevSock.close()
    }
    if (gimbalHbTimer) clearInterval(gimbalHbTimer)
    sock.send(JSON.stringify({ type: 'heartbeat' }))
    gimbalHbTimer = setInterval(() => {
      if (gimbalWs === sock && sock.readyState === WebSocket.OPEN) {
        sock.send(JSON.stringify({ type: 'heartbeat' }))
      }
    }, 1000)
  }
  sock.onmessage = (ev) => {
    if (gimbalWs !== sock) return
    try {
      const msg = JSON.parse(ev.data)
      if (msg?.status) applyRealGimbalStatus(msg.status)
      if (msg?.revoked) {
        logTerm('[INFO] 控制会话已因急停/重授权刷新，正在无中断切换新租约…')
        connectGimbalWs({ forceSwap: true })
      } else if (msg?.ok === false && msg?.error) {
        logTerm(`[ERR] ${msg.error}`)
      }
    } catch {
      // ignore malformed frames
    }
  }
  sock.onclose = () => {
    if (gimbalWs === sock) {
      gimbalWs = null
      if (gimbalHbTimer) {
        clearInterval(gimbalHbTimer)
        gimbalHbTimer = null
      }
      if (!mapUnmounted && workbenchStore.backendOnline) {
        gimbalWsReconnectTimer = setTimeout(() => connectGimbalWs(), 1500)
      }
    }
  }
}

async function refreshPorts() {
  try {
    const data = await fetchGimbalPorts({ timeoutMs: 1800 })
    const list = normalizePortList(data?.ports)
    if (list.length > 0) {
      ports.value = list
      if (!list.includes(selectedPort.value)) {
        selectedPort.value = list[0]
      }
      logTerm(`[RX] PORTS ${list.join(', ')}`)
      return
    }
  } catch {
    // SIM fallback
  }
  logTerm('[INFO] 后端离线或无可用串口，使用本地模拟串口 COM6 (SIM)')
}

async function syncGimbalStatus() {
  if (!workbenchStore.backendOnline) return
  try {
    const data = await fetchGimbalStatus({ timeoutMs: 1800 })
    if (data?.status) applyRealGimbalStatus(data.status)
    if (!logsHydrated && Array.isArray(data?.logs) && data.logs.length > 0) {
      logsHydrated = true
      termLogs.value = data.logs.slice(-40).map((l) => `[${l.ts || ''}] [${l.dir || 'RX'}] ${l.text || ''}`)
    }
  } catch {
    // keep current state
  }
}

async function toggleConnect() {
  if (workbenchStore.backendOnline && !selectedPort.value.includes('(SIM)')) {
    try {
      if (connected.value) {
        const data = await disconnectGimbal({ timeoutMs: 2500 })
        applyRealGimbalStatus(data?.status || { connected: false, armed: false, pwm_on: false })
        logTerm('[RX] DISCONNECTED')
        workbenchStore.showToast('已断开真实云台串口')
      } else {
        const data = await connectGimbal(selectedPort.value, Number(workbenchStore.settings.baudRate) || 115200, { timeoutMs: 3500 })
        applyRealGimbalStatus(data?.status)
        connectGimbalWs()
        logTerm(`[RX] CONNECTED ${selectedPort.value}${data?.status?.mock ? ' (MOCK)' : ''}`)
        workbenchStore.showToast(`已连接 ${selectedPort.value}`)
      }
      return
    } catch (err) {
      logTerm(`[ERR] 串口操作失败: ${err?.message || 'Unknown error'}`)
      workbenchStore.showToast(`串口操作失败：${err?.message || '请检查端口号与权限'}`)
      return
    }
  }
  simConnected.value = !simConnected.value
  logTerm(simConnected.value ? `[SIM] 模拟连接 ${selectedPort.value}（未打开真实串口）` : '[SIM] 断开模拟连接')
  workbenchStore.showToast(simConnected.value ? `[SIM] 已切换模拟连接 ${selectedPort.value}` : '[SIM] 已断开模拟连接')
}

async function initAndArm() {
  if (workbenchStore.backendOnline && connected.value) {
    try {
      const data = await initGimbal({ timeoutMs: 3500 })
      applyRealGimbalStatus(data?.status)
      connectGimbalWs({ forceSwap: true })
      logTerm('[RX] INIT & ARM → OK')
      workbenchStore.showToast('真实云台 INIT & ARM 已就绪')
      return
    } catch (err) {
      logTerm(`[ERR] INIT & ARM 失败: ${err?.message || 'Unknown error'}`)
      workbenchStore.showToast(`INIT & ARM 失败：${err?.message || '请检查串口'}`)
      return
    }
  }
  armed.value = true
  pwmOn.value = true
  logTerm('[SIM] INIT & ARM → 仅本地状态就绪（未下发真实舵机）')
  workbenchStore.showToast('[SIM] INIT & ARM 本地模拟就绪')
}

async function reArm() {
  if (workbenchStore.backendOnline && connected.value) {
    try {
      const data = await armGimbal({ timeoutMs: 2500 })
      applyRealGimbalStatus(data?.status)
      connectGimbalWs({ forceSwap: true })
      logTerm('[RX] ARM → OK')
      workbenchStore.showToast('真实云台已重新授权 ARM')
      return
    } catch (err) {
      logTerm(`[ERR] ARM 失败: ${err?.message || 'Unknown error'}`)
      workbenchStore.showToast(`ARM 失败：${err?.message || '请检查状态'}`)
      return
    }
  }
  armed.value = true
  pwmOn.value = true
  logTerm('[SIM] ARM → 仅本地状态授权')
  workbenchStore.showToast('[SIM] 已模拟重新授权 ARM')
}

async function goHome() {
  if (workbenchStore.backendOnline && connected.value) {
    try {
      const data = await homeGimbal({ timeoutMs: 3000 })
      applyRealGimbalStatus(data?.status || data)
      logTerm('[RX] HOME → OK')
      return
    } catch (err) {
      logTerm(`[ERR] HOME 失败: ${err?.message || 'Unknown error'}`)
      workbenchStore.showToast(`HOME 失败：${err?.message || '请检查授权'}`)
      return
    }
  }
  panDeg.value = 0
  tiltDeg.value = 0
  irObj.value = sampleField(0.5, 0.5)
  logTerm('[SIM] HOME → PAN=+0.0 TILT=+0.0')
}

function markLaserRef() {
  laserRef = { pan: panDeg.value, tilt: tiltDeg.value }
  logTerm(`[CAL] 记录激光参考点 (${fmtDeg(panDeg.value)}, ${fmtDeg(tiltDeg.value)})`)
}

function markPeakRef() {
  peakRef = { pan: panDeg.value, tilt: tiltDeg.value }
  logTerm(`[CAL] 记录红外峰值点 (${fmtDeg(panDeg.value)}, ${fmtDeg(tiltDeg.value)})`)
}

function applyRealThermalField(state) {
  const parsedScan = parseThermalScanState(state)
  if (parsedScan.done > 0 || parsedScan.total > 0) {
    scanCount.value = parsedScan.done
  }
  const fieldGrid = state?.field?.grid
  if (!Array.isArray(fieldGrid) || fieldGrid.length === 0) return
  let minV = Infinity
  let maxV = -Infinity
  const h = Math.min(GH, fieldGrid.length)
  grid.fill(NaN)
  for (let y = 0; y < h; y += 1) {
    const row = fieldGrid[y]
    if (!Array.isArray(row)) continue
    const w = Math.min(GW, row.length)
    for (let x = 0; x < w; x += 1) {
      const val = row[x]
      if (typeof val === 'number' && Number.isFinite(val)) {
        grid[y * GW + x] = val
        if (val < minV) minV = val
        if (val > maxV) maxV = val
      }
    }
  }
  if (Number.isFinite(minV)) {
    tStats.min = minV
    tStats.max = maxV
    tStats.mid = (minV + maxV) / 2
  } else {
    tStats.min = NaN
    tStats.max = NaN
    tStats.mid = NaN
  }
  isLiveThermalFrame.value = true
  drawThermal()
}

async function refreshThermalHistory() {
  if (!workbenchStore.backendOnline) return
  try {
    const data = await fetchThermalHistory({ timeoutMs: 2000 })
    if (Array.isArray(data?.scans)) {
      thermalHistory.value = data.scans.map((s) => ({
        id: String(s.scan_id ?? s.id),
        label: `#${s.scan_id ?? s.id} · ${s.created_at || '实测热场'}`,
        real: true,
      }))
    }
  } catch {
    // keep existing list
  }
}

async function applyIrOffset() {
  if (laserRef && peakRef) {
    irOffset.pan = Number((peakRef.pan - laserRef.pan).toFixed(2))
    irOffset.tilt = Number((peakRef.tilt - laserRef.tilt).toFixed(2))
  }
  if (isRealHardware.value) {
    try {
      await setGimbalIrOffset(irOffset.pan, irOffset.tilt, { timeoutMs: 3000 })
      logTerm(`[RX] IROFFSET ${irOffset.pan} ${irOffset.tilt} → OK`)
      workbenchStore.showToast('真实云台已保存红外-激光视差补偿')
      return
    } catch (err) {
      logTerm(`[ERR] IROFFSET 失败: ${err?.message || 'Unknown error'}`)
      workbenchStore.showToast(`IROFFSET 失败：${err?.message || '设备未确认'}`)
      return
    }
  }
  logTerm(`[SIM] IROFFSET ${irOffset.pan} ${irOffset.tilt}`)
  workbenchStore.showToast('[SIM] 已应用红外-激光视差补偿')
}

function recordNextPoint() {
  const idx = nextCpIndex.value >= 0 ? nextCpIndex.value : 4
  controlPoints[idx].pan = panDeg.value
  controlPoints[idx].tilt = tiltDeg.value
  controlPoints[idx].recorded = true
  logTerm(`[CAL] 记录 ${controlPoints[idx].label}: (${fmtDeg(panDeg.value)}, ${fmtDeg(tiltDeg.value)})`)
}

function selectAndRecordHint(idx) {
  const cp = controlPoints[idx]
  panDeg.value = cp.pan
  tiltDeg.value = cp.tilt
}

async function applyHomography() {
  if (isRealHardware.value) {
    try {
      const corners = controlPoints.slice(0, 4).map((c) => ({
        u: c.u,
        v: c.v,
        pan_deg: c.pan,
        tilt_deg: c.tilt,
      }))
      const center = controlPoints[4]?.recorded
        ? { u: controlPoints[4].u, v: controlPoints[4].v, pan_deg: controlPoints[4].pan, tilt_deg: controlPoints[4].tilt }
        : null
      const solved = await solveCalibrationHomography(corners, center, { timeoutMs: 3000 })
      solvedHomography.value = solved?.homography || solved
      await applyGimbalHomography({
        homography: solvedHomography.value,
        clearance_verified: clearanceVerified.value,
        cal_id: activeCalId.value,
        allow_unverified_preview: activeCalId.value === null,
      }, { timeoutMs: 3000 })
      calApplied.value = true
      logTerm('[RX] SQHOMOG → OK (real 3×3 homography active)')
      workbenchStore.showToast('真实单应标定矩阵已下发')
      return
    } catch (err) {
      logTerm(`[ERR] SQHOMOG 失败: ${err?.message || 'Unknown error'}`)
      workbenchStore.showToast(`单应下发失败：${err?.message || '请勾选机械限位确认或检查串口'}`)
      return
    }
  }
  calApplied.value = true
  logTerm('[SIM] SQHOMOG → OK (local preview only)')
  workbenchStore.showToast('[SIM] 单应标定矩阵已本地模拟就绪')
}

async function drawSquare() {
  if (isRealHardware.value) {
    try {
      await drawGimbalSquare(1, { timeoutMs: 4000 })
      logTerm('[RX] SQDRAW 1 → OK')
      workbenchStore.showToast('真实云台正在执行正方形轨迹')
      return
    } catch (err) {
      logTerm(`[ERR] SQDRAW 失败: ${err?.message || 'Unknown error'}`)
      workbenchStore.showToast(`SQDRAW 失败：${err?.message || '请先标定并授权'}`)
      return
    }
  }
  logTerm('[SIM] SQDRAW 1 → 正在模拟绘制标定正方形 1 圈')
  workbenchStore.showToast('[SIM] 正在执行正方形轨迹演示')
}

async function fivePointCheck() {
  if (isRealHardware.value) {
    try {
      await checkGimbalCorners({ timeoutMs: 4000 })
      logTerm('[RX] CORNERS → OK')
      workbenchStore.showToast('真实云台正在执行五点/四角校验')
      return
    } catch (err) {
      logTerm(`[ERR] CORNERS 失败: ${err?.message || 'Unknown error'}`)
      workbenchStore.showToast(`五点校验失败：${err?.message || '请先授权并标定'}`)
      return
    }
  }
  logTerm('[SIM] CHECK5 → 五点校验完成')
  workbenchStore.showToast('五点校验完成（SIM）')
}

async function applySpeed() {
  if (workbenchStore.backendOnline && connected.value) {
    try {
      await setGimbalSpeed(Number(speedDegS.value), { timeoutMs: 2500 })
      logTerm(`[RX] SQSPEED ${speedDegS.value} → OK`)
      workbenchStore.showToast(`已下发角速度 ${speedDegS.value} °/s`)
      return
    } catch (err) {
      logTerm(`[ERR] SQSPEED 失败: ${err?.message || 'Unknown error'}`)
      return
    }
  }
  logTerm(`[SIM] SQSPEED ${speedDegS.value}`)
  workbenchStore.showToast(`[SIM] 梯形参考角速度已设为 ${speedDegS.value} °/s`)
}

function gotoValidation(vp) {
  panDeg.value = vp.pan
  tiltDeg.value = vp.tilt
  logTerm(`[TX] GOTO ${vp.id} (${fmtDeg(vp.pan)}, ${fmtDeg(vp.tilt)})`)
}

function calcValidation() {
  const rawErrs = validationPoints.map((v) => v.errMm)
  if (rawErrs.some((val) => val === '' || val === null || val === undefined || !Number.isFinite(Number(val)) || Number(val) < 0)) {
    valResult.pass = false
    valResult.rmse = null
    valResult.text = '请填写全部验证点的有效非负误差后再计算（不能为空）。'
    return
  }
  const errs = rawErrs.map((val) => Number(val))
  const rmse = Math.sqrt(errs.reduce((a, b) => a + b * b, 0) / errs.length)
  const maxE = Math.max(...errs)
  const pass = rmse <= 35 && maxE <= 50
  valResult.pass = pass
  valResult.rmse = rmse
  valResult.text = `${pass ? '验收通过 ✓（SIM）' : '超限 ✗'}：RMSE = ${rmse.toFixed(1)} mm，单点最大 = ${maxE.toFixed(1)} mm`
}

function saveCalibration() {
  calcValidation()
  if (!valResult.pass || valResult.rmse === null || !clearanceVerified.value) {
    workbenchStore.showToast('请先完成验收计算（通过）并勾选机械限位确认后再保存')
    return
  }
  const id = Math.max(0, ...calVersions.value.map((v) => Number(v.id) || 0)) + 1
  calVersions.value.forEach((v) => { v.active = false })
  calVersions.value.unshift({ id, name: `sim_cal_v${id}`, rmse: Number(valResult.rmse.toFixed(1)), time: '刚刚 (SIM)', active: true })
  workbenchStore.showToast(`[SIM] 已保存本地演示记录 #${id}（未写入 SQLite）`)
}

function exportJson() {
  const blob = new Blob([JSON.stringify({ controlPoints, validationPoints, irOffset }, null, 2)], { type: 'application/json' })
  const a = document.createElement('a')
  a.href = URL.createObjectURL(blob)
  a.download = 'thermo_owl_calibration.json'
  a.click()
}

async function refreshHistory() {
  if (workbenchStore.backendOnline) {
    try {
      const data = await fetchCalibrationVersions({ timeoutMs: 2000 })
      if (Array.isArray(data?.versions)) {
        calVersions.value = data.versions.map((v) => ({
          id: v.cal_id ?? v.id,
          name: v.name || `cal_v${v.cal_id ?? v.id}`,
          rmse: v.rmse_mm ?? v.rmse ?? '—',
          time: v.created_at || 'SQLite',
          active: Boolean(v.is_active ?? v.active),
          homography: v.homography || null,
          clearanceVerified: Boolean(v.clearance_verified),
        }))
        const activeVer = calVersions.value.find((v) => v.active && v.homography)
        if (activeVer) {
          activeCalId.value = activeVer.id
          solvedHomography.value = activeVer.homography
          if (activeVer.clearanceVerified) clearanceVerified.value = true
          calApplied.value = true
        }
        logTerm(`[RX] CAL LIST refreshed (${calVersions.value.length} versions${activeVer ? `, active=#${activeVer.id}` : ''})`)
        return
      }
    } catch {
      // fall back to log
    }
  }
  logTerm('[SIM] CAL LIST refreshed (local preview)')
}

function activateVersion(v) {
  calVersions.value.forEach((x) => { x.active = x.id === v.id })
  activeCalId.value = v.id
  solvedHomography.value = v.homography || null
  if (v.clearanceVerified) clearanceVerified.value = true
  calApplied.value = true
  workbenchStore.showToast(`已选中版本 #${v.id}`)
}

async function startThermalScan() {
  if (scanning.value || scanTransitioning.value) return
  if (workbenchStore.realScanPhase !== 'IDLE') {
    workbenchStore.showToast(`当前扫描状态为 ${workbenchStore.realScanPhase}，请等待后端确认后再启动`)
    return
  }
  if (isRealHardware.value) {
    const pollGen = ++scanPollGen
    let pollInFlight = false
    scanning.value = true
    workbenchStore.setMascotState('scanning', '7×7 实测扫描中…')
    const startRes = await scanLifecycle.start({
      homography: solvedHomography.value,
      cal_id: activeCalId.value,
      clearance_verified: clearanceVerified.value,
      allow_unverified_preview: activeCalId.value === null,
      rows: 7,
      cols: 7,
      use_ir_offset: opts.irOffset,
      use_mpc: opts.useMpc,
    })
    if (!startRes.ok) {
      scanning.value = false
      if (startRes.reason === 'stop_failed') {
        workbenchStore.setMascotState('alert', 'STOP 未确认（状态未知）', 5000)
        logTerm(`[ERR] 补偿 STOP 失败，状态已锁定为 UNKNOWN: ${startRes.error?.message || '请核验物理急停'}`)
        workbenchStore.showToast('STOP 未获设备确认，状态未知，请核验物理开关')
      } else if (startRes.reason === 'start_failed') {
        workbenchStore.setMascotState('idle')
        logTerm(`[ERR] SCAN_START 失败: ${startRes.error?.message || 'Unknown error'}`)
        workbenchStore.showToast(`启动实测扫描失败：${startRes.error?.message || '请先下发单应标定并确认限位'}`)
      }
      return
    }
    if (pollGen !== scanPollGen || mapUnmounted) {
      return
    }
    logTerm(`[RX] SCAN_START 7x7 offset=${opts.irOffset ? 1 : 0} mpc=${opts.useMpc ? 1 : 0}`)
    scanPollTimer = setInterval(async () => {
      if (pollInFlight || pollGen !== scanPollGen || mapUnmounted) return
      pollInFlight = true
      try {
        const st = await fetchThermalState({ timeoutMs: 2000 })
        if (pollGen !== scanPollGen || mapUnmounted) return
        const parsed = scanLifecycle.syncPhaseFromBackend(st, latestGimbalStatus)
        applyRealThermalField(st)
        if (parsed.phase !== 'running') {
          stopThermalScan(false)
          if (parsed.phase === 'completed') {
            workbenchStore.setMascotState('success', '实测热场扫描完成', 3500)
            logTerm(`[RX] SCAN_DONE ${parsed.done}/${parsed.total || parsed.done} real thermal field updated`)
            refreshThermalHistory()
          } else if (parsed.phase === 'partial') {
            workbenchStore.setMascotState('alert', '扫描部分完成（有效点不足）', 4500)
            logTerm(`[WARN] SCAN_PARTIAL ${parsed.done}/${parsed.total || '?'} 有效点不足，未标为完整扫描`)
            workbenchStore.showToast(`实测扫描部分完成（${parsed.done}/${parsed.total || '?'}，有效点不足）`)
            refreshThermalHistory()
          } else if (parsed.phase === 'cancelled') {
            workbenchStore.setMascotState('idle', '实测扫描已取消')
            logTerm(`[RX] SCAN_CANCELLED at ${parsed.done}/${parsed.total || '?'}`)
          } else if (parsed.phase === 'failed') {
            workbenchStore.setMascotState('alert', '实测扫描失败', 4500)
            logTerm(`[ERR] SCAN_FAILED: ${parsed.error || '设备返回失败终态'}`)
            workbenchStore.showToast(`实测扫描失败：${parsed.error || '请检查串口与限位'}`)
          } else {
            workbenchStore.setMascotState('idle')
            logTerm('[RX] SCAN_IDLE 未收到完成确认')
          }
        }
      } catch {
        // keep polling until stopped or superseded
      } finally {
        pollInFlight = false
      }
    }, 350)
    return
  }
  scanning.value = true
  isLiveThermalFrame.value = false
  scanCount.value = 0
  workbenchStore.setMascotState('scanning', '7×7 红外扫描中…')
  buildGrid(0)
  drawThermal()
  logTerm(`[SIM] SCAN_START 7x7 offset=${opts.irOffset ? 1 : 0} mpc=${opts.useMpc ? 1 : 0}`)
  scanTimer = setInterval(() => {
    scanCount.value += 1
    const r = Math.floor((scanCount.value - 1) / 7)
    const c = (scanCount.value - 1) % 7
    const sc = r % 2 === 0 ? c : 6 - c
    const u = sc / 6
    const v = r / 6
    panDeg.value = -28 + u * 56
    tiltDeg.value = 16 - v * 32
    irObj.value = sampleField(u, v)
    if (irObj.value > irPeak.value) irPeak.value = irObj.value
    buildGrid(scanCount.value)
    drawThermal()
    if (scanCount.value >= 49) {
      stopThermalScan(false, { fromSim: true })
      workbenchStore.setMascotState('success', '热场扫描完成（SIM）', 3500)
      logTerm('[SIM] SCAN_DONE 49/49 points reconstructed')
    }
  }, 110)
}

async function stopThermalScan(revertMascot = true, opts = {}) {
  const fromSim = Boolean(opts?.fromSim)
  scanPollGen += 1
  scanning.value = false
  if (scanTimer) {
    clearInterval(scanTimer)
    scanTimer = null
  }
  if (scanPollTimer) {
    clearInterval(scanPollTimer)
    scanPollTimer = null
  }
  if (!fromSim) {
    if (revertMascot && (realConnected.value || workbenchStore.realScanPhase !== 'IDLE')) {
      const res = await scanLifecycle.stop()
      if (!res.ok && res.reason !== 'cancelled') {
        workbenchStore.setMascotState('alert', 'STOP 未确认（状态未知）', 5000)
        logTerm(`[ERR] STOP 失败: ${res.error?.message || '设备未确认停止，请核验物理急停开关'}`)
        workbenchStore.showToast(`STOP 未获设备确认：${res.error?.message || '请核验物理开关'}`)
      }
    } else if (!revertMascot && workbenchStore.realScanPhase === 'RUNNING') {
      workbenchStore.realScanPhase = 'IDLE'
    }
  }
  if (revertMascot && workbenchStore.mascotState === 'scanning') {
    workbenchStore.setMascotState('idle')
  }
}

async function replayHistory() {
  if (selectedHistory.value !== 'live' && workbenchStore.backendOnline) {
    const item = thermalHistory.value.find((h) => h.id === selectedHistory.value)
    if (item?.real) {
      try {
        const data = await fetchThermalHistoryItem(item.id, { timeoutMs: 2500 })
        applyRealThermalField(data)
        logTerm(`[RX] 加载历史实测热场 #${item.id}`)
        return
      } catch (err) {
        logTerm(`[ERR] 加载历史热场失败: ${err?.message || 'Unknown error'}`)
      }
    }
  }
  isLiveThermalFrame.value = false
  const shift = selectedHistory.value === 'h1' ? -0.06 : selectedHistory.value === 'h2' ? 0.05 : 0
  scanCount.value = 49
  buildGrid(49, shift)
  drawThermal()
}

async function sendRawCmd() {
  const c = rawCmd.value.trim()
  if (!c) return
  rawCmd.value = ''
  logTerm(`[TX] ${c}`)
  if (workbenchStore.backendOnline && connected.value) {
    try {
      const data = await sendGimbalRaw(c, { timeoutMs: 3000 })
      if (data?.status) applyRealGimbalStatus(data.status)
      logTerm(`[RX] ${data?.reply ?? 'OK'}`)
      return
    } catch (err) {
      logTerm(`[ERR] ${err?.message || 'Command failed'}`)
      return
    }
  }
  const head = c.split(/\s+/)[0].toUpperCase()
  const known = ['STATUS', 'HOME', 'SQSPEED', 'SQDRAW', 'CHECK5', 'ARM', 'STOP', 'IROFFSET', 'SQHOMOG']
  if (known.includes(head)) {
    logTerm(`[SIM] 已记录演示指令 ${head}（未连接真实串口）`)
  } else {
    logTerm(`[SIM] 未知指令或未连接真实串口：${c}`)
  }
}

function startJoy(ev) {
  joyDragging = true
  updateJoy(ev)
  window.addEventListener('pointermove', updateJoy)
  window.addEventListener('pointerup', endJoy)
}

function updateJoy(ev) {
  if (!joyDragging || !joyPadRef.value) return
  const rect = joyPadRef.value.getBoundingClientRect()
  const cx = rect.left + rect.width / 2
  const cy = rect.top + rect.height / 2
  const maxR = 34
  const dx = ev.clientX - cx
  const dy = ev.clientY - cy
  const d = Math.hypot(dx, dy)
  const k = d > maxR ? maxR / d : 1
  joyOffset.x = dx * k
  joyOffset.y = dy * k
  const dpan = (joyOffset.x / maxR) * joyScale.value * 1.4
  const dtilt = -(joyOffset.y / maxR) * joyScale.value * 1.1
  panDeg.value = Math.max(-45, Math.min(45, panDeg.value + dpan))
  tiltDeg.value = Math.max(-24, Math.min(24, tiltDeg.value + dtilt))
  if (isRealHardware.value) {
    const now = performance.now()
    if (now - lastMotionCallAt >= 120) {
      lastMotionCallAt = now
      const dp = Number(dpan.toFixed(2))
      const dt = Number(dtilt.toFixed(2))
      if (gimbalWs && gimbalWs.readyState === WebSocket.OPEN) {
        gimbalWs.send(JSON.stringify({ type: 'jog', dpan_deg: dp, dtilt_deg: dt }))
      } else {
        jogGimbal(dp, dt, { timeoutMs: 1200 }).catch(() => {})
      }
    }
  } else {
    irObj.value = sampleField((panDeg.value + 45) / 90, (24 - tiltDeg.value) / 48)
  }
}

function endJoy() {
  joyDragging = false
  joyOffset.x = 0
  joyOffset.y = 0
  window.removeEventListener('pointermove', updateJoy)
  window.removeEventListener('pointerup', endJoy)
}

function aimArena(ev) {
  const svg = arenaSvgRef.value
  if (!svg) return
  const rect = svg.getBoundingClientRect()
  const x = ((ev.clientX - rect.left) / rect.width) * 600
  const y = ((ev.clientY - rect.top) / rect.height) * 360
  const u = Math.max(0, Math.min(1, (x - 36) / 528))
  const v = Math.max(0, Math.min(1, (y - 24) / 312))
  panDeg.value = -45 + u * 90
  tiltDeg.value = 24 - v * 48
  if (isRealHardware.value) {
    const now = performance.now()
    if (now - lastMotionCallAt >= 120) {
      lastMotionCallAt = now
      const p = Number(panDeg.value.toFixed(2))
      const t = Number(tiltDeg.value.toFixed(2))
      if (gimbalWs && gimbalWs.readyState === WebSocket.OPEN) {
        gimbalWs.send(JSON.stringify({ type: 'aim', pan_deg: p, tilt_deg: t }))
      } else {
        aimGimbal(p, t, { timeoutMs: 1200 }).catch(() => {})
      }
    }
  } else {
    irObj.value = sampleField(u, v)
  }
}

function startArenaAim(ev) {
  arenaDragging = true
  aimArena(ev)
}
function moveArenaAim(ev) {
  if (arenaDragging) aimArena(ev)
}
function endArenaAim() {
  arenaDragging = false
}

watch(
  validationPoints,
  () => {
    valResult.pass = false
    valResult.rmse = null
    valResult.text = '误差已修改，请重新点击「计算误差」验收'
  },
  { deep: true },
)

watch([palette, () => opts.contours, () => opts.pointLabels], () => {
  drawThermal()
})

watch(
  () => workbenchStore.emergencyStopSeq,
  () => {
    stopThermalScan()
    armed.value = false
    pwmOn.value = false
    logTerm('[ESTOP] STOP triggered → PWM=0 ARM=0 (激光保持独立供电)')
  },
)

watch(
  () => workbenchStore.backendOnline,
  (online) => {
    if (online) {
      refreshPorts()
      syncGimbalStatus()
      connectGimbalWs()
      refreshHistory()
      refreshThermalHistory()
    } else {
      disconnectGimbalWs()
    }
  },
)

onMounted(() => {
  mapUnmounted = false
  buildGrid(49)
  drawThermal()
  if (workbenchStore.backendOnline) {
    refreshPorts()
    connectGimbalWs()
    refreshHistory()
    refreshThermalHistory()
    Promise.all([
      syncGimbalStatus(),
      fetchThermalState({ timeoutMs: 2000 }),
    ])
      .then(([, st]) => {
        if (mapUnmounted) return
        const parsed = scanLifecycle.syncPhaseFromBackend(st, latestGimbalStatus)
        scanning.value = parsed.phase === 'running'
        applyRealThermalField(st)
      })
      .catch(() => {
        // leave existing realScanPhase untouched on transient failure
      })
  }
  statusPollTimer = setInterval(() => {
    if (workbenchStore.backendOnline && isRealHardware.value && !scanning.value) {
      syncGimbalStatus()
    }
  }, 2000)
})

onBeforeUnmount(() => {
  mapUnmounted = true
  if (statusPollTimer) {
    clearInterval(statusPollTimer)
    statusPollTimer = null
  }
  disconnectGimbalWs()
  stopThermalScan()
  endJoy()
})
</script>

<style scoped>
.bench-page {
  display: flex;
  flex-direction: column;
  gap: 12px;
}

.conn-bar {
  padding: 10px 14px;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  flex-wrap: wrap;
}

.conn-left {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  flex-wrap: wrap;
}

.ctrl-select {
  padding: 5px 8px;
  border-radius: 9px;
  border: 1px solid var(--border-strong);
  background: var(--surface-muted);
  color: var(--ink);
  font-size: 0.74rem;
}
.ctrl-select--sm {
  padding: 3px 6px;
  font-size: 0.68rem;
}

.mini-btn {
  padding: 5px 10px;
  border-radius: 999px;
  border: 1px solid var(--border-strong);
  background: var(--surface-muted);
  color: var(--ink);
  font-size: 0.72rem;
  font-weight: 600;
  cursor: pointer;
}
.mini-btn--primary { background: var(--ios-blue); border-color: transparent; color: #fff; }
.mini-btn--accent { background: var(--ios-orange); border-color: transparent; color: #fff; }
.mini-btn:disabled { opacity: 0.45; cursor: default; }

.status-pills {
  display: inline-flex;
  gap: 5px;
}

.sp {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 3px 8px;
  border-radius: 999px;
  font-family: var(--font-pixel);
  font-size: 0.78rem;
  color: var(--muted);
  background: var(--surface-muted);
  border: 1px solid var(--border);
}
.sp i { width: 6px; height: 6px; border-radius: 50%; background: var(--muted); }
.sp.is-ok { color: var(--success); }
.sp.is-ok i { background: var(--ios-green); }
.sp.is-sim { color: var(--warning); }
.sp.is-sim i { background: var(--ios-orange); }

.readout-strip {
  display: inline-flex;
  gap: 12px;
  flex-wrap: wrap;
}

.ro {
  display: flex;
  flex-direction: column;
  line-height: 1.05;
}
.ro span { font-size: 0.62rem; color: var(--muted); }
.ro strong { font-family: var(--font-pixel); font-size: 1.08rem; color: var(--ink); }
.ro strong.is-obj { color: var(--ios-orange); }
.ro strong.is-peak { color: var(--ios-red); }
.ro strong.is-amb { color: var(--ios-green); }

.safety-strip {
  display: flex;
  align-items: center;
  gap: 8px;
  padding: 7px 12px;
  border-radius: 12px;
  background: rgba(255, 149, 0, 0.12);
  border: 1px solid rgba(255, 149, 0, 0.28);
  font-size: 0.72rem;
  color: var(--ink-soft);
}
.safety-tag {
  padding: 2px 6px;
  border-radius: 5px;
  font-family: var(--font-pixel);
  font-size: 0.76rem;
  background: var(--ios-orange);
  color: #fff;
  flex-shrink: 0;
}

.bench-layout {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 340px;
  gap: 14px;
  align-items: stretch;
}

.map-main-col {
  display: flex;
  flex-direction: column;
  gap: 14px;
  min-width: 0;
}

.lower-deck {
  display: grid;
  grid-template-columns: 0.92fr 1.08fr;
  gap: 14px;
  align-items: stretch;
}

.deck-card {
  padding: 13px;
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.deck-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 8px;
}

.deck-pane {
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.wizard-card,
.stage-card {
  padding: 14px;
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.term-card {
  border-radius: 18px;
  overflow: hidden;
  background: #0d1422;
  border: 1px solid rgba(148, 179, 255, 0.18);
  color: #cbd5e1;
  display: flex;
  flex-direction: column;
}

.term-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  padding: 8px 12px;
  background: rgba(255, 255, 255, 0.04);
}

.term-title {
  color: #93c5fd;
  font-family: var(--font-mono);
  font-size: 0.7rem;
  font-weight: 600;
}

.term-body {
  flex: 1;
  min-height: 92px;
  max-height: 120px;
  overflow-y: auto;
  padding: 6px 12px;
  font-family: var(--font-mono);
  font-size: 0.67rem;
  line-height: 1.5;
}

.term-form {
  display: flex;
  gap: 6px;
  padding: 8px 10px;
  border-top: 1px solid rgba(148, 179, 255, 0.12);
}

.raw-inp {
  flex: 1;
  min-width: 0;
  padding: 4px 8px;
  border-radius: 7px;
  border: 1px solid rgba(148, 179, 255, 0.25);
  background: rgba(0, 0, 0, 0.35);
  color: #f8fafc;
  font-family: var(--font-mono);
  font-size: 0.7rem;
}

@media (max-width: 1120px) {
  .bench-layout,
  .lower-deck,
  .viewports.is-dual {
    grid-template-columns: 1fr;
  }
}

.mini-seg {
  display: inline-flex;
  padding: 2px;
  border-radius: 999px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
}
.seg-full { display: grid; grid-template-columns: 1fr 1fr; }
.mini-seg-btn {
  border: none;
  background: transparent;
  color: var(--muted);
  font-size: 0.7rem;
  font-weight: 600;
  padding: 4px 10px;
  border-radius: 999px;
  cursor: pointer;
}
.mini-seg-btn.is-active {
  background: var(--surface);
  color: var(--ink);
  box-shadow: 0 1px 4px rgba(15, 23, 42, 0.12);
}

.step-pane { display: flex; flex-direction: column; gap: 10px; }
.sub-box {
  padding: 9px;
  border-radius: 12px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
  display: flex;
  flex-direction: column;
  gap: 7px;
}
.sub-box-head { display: flex; justify-content: space-between; align-items: center; gap: 6px; }
.sub-title { font-size: 0.74rem; font-weight: 600; color: var(--ink); }
.sub-meta { font-size: 0.65rem; color: var(--muted); }
.panel-title { margin: 0; font-size: 0.84rem; font-weight: 600; }

.btn-row-4 { display: grid; grid-template-columns: repeat(4, 1fr); gap: 4px; }
.btn-row-2 { display: grid; grid-template-columns: 1fr 1fr; gap: 6px; }
.btn-block { width: 100%; }

.xs-btn {
  padding: 4px 7px;
  border-radius: 8px;
  border: 1px solid var(--border-strong);
  background: var(--surface);
  color: var(--ink);
  font-size: 0.68rem;
  font-weight: 600;
  cursor: pointer;
}
.xs-btn--primary { background: var(--ios-blue); border-color: transparent; color: #fff; }
.xs-btn--accent { background: var(--ios-orange); border-color: transparent; color: #fff; }

.joy-dock { display: grid; grid-template-columns: 108px 1fr; gap: 10px; align-items: center; }
.joy-pad {
  position: relative;
  width: 104px;
  height: 104px;
  border-radius: 50%;
  background: radial-gradient(circle, rgba(0, 122, 255, 0.12), rgba(15, 23, 42, 0.08));
  border: 1px solid var(--border-strong);
  display: grid;
  place-items: center;
  touch-action: none;
  cursor: grab;
}
.joy-ring { width: 58px; height: 58px; border-radius: 50%; border: 1px dashed var(--border-strong); }
.joy-dir { position: absolute; font-size: 0.58rem; color: var(--muted); }
.j-n { top: 4px; }
.j-s { bottom: 4px; }
.j-w { left: 6px; }
.j-e { right: 6px; }
.joy-knob {
  position: absolute;
  width: 30px;
  height: 30px;
  border-radius: 50%;
  background: linear-gradient(135deg, #0a84ff, #007aff);
  box-shadow: 0 4px 12px rgba(0, 122, 255, 0.4);
}
.joy-side { display: flex; flex-direction: column; gap: 4px; }
.spd-btn {
  padding: 4px 8px;
  border-radius: 7px;
  border: 1px solid var(--border);
  background: var(--surface-muted);
  color: var(--ink-soft);
  font-size: 0.66rem;
  cursor: pointer;
  text-align: left;
}
.spd-btn.is-active { background: var(--accent-soft); border-color: rgba(0, 122, 255, 0.4); color: var(--ios-blue); font-weight: 600; }

.cp-grid { display: grid; grid-template-columns: repeat(5, 1fr); gap: 4px; }
.cp-chip {
  padding: 4px 2px;
  border-radius: 7px;
  border: 1px solid var(--border);
  background: var(--surface);
  text-align: center;
  cursor: pointer;
}
.cp-chip.is-done { border-color: rgba(52, 199, 89, 0.45); background: var(--success-soft); }
.cp-chip.is-next { border-color: var(--ios-blue); }
.cp-k { display: block; font-size: 0.6rem; font-weight: 700; }
.cp-v { display: block; font-size: 0.56rem; color: var(--muted); }
.fit-note { font-size: 0.66rem; color: var(--muted); line-height: 1.4; }
.fit-note.is-ok { color: var(--success); font-weight: 600; }

.vp-row { display: grid; grid-template-columns: 1fr auto 52px auto; align-items: center; gap: 6px; font-size: 0.72rem; }
.vp-inp { padding: 3px 5px; border-radius: 6px; border: 1px solid var(--border-strong); background: var(--surface); color: var(--ink); font-size: 0.7rem; }
.chk-row { display: flex; gap: 6px; font-size: 0.68rem; color: var(--ink-soft); line-height: 1.4; }

.stage-head { display: flex; justify-content: space-between; align-items: center; gap: 8px; flex-wrap: wrap; }
.scan-controls { display: inline-flex; gap: 6px; }
.sp--warn {
  cursor: pointer;
  color: var(--warning);
  background: var(--warning-soft);
  border-color: rgba(255, 149, 0, 0.3);
}

.opt-bar {
  display: flex;
  align-items: center;
  gap: 6px;
  flex-wrap: wrap;
}

.opt-pill {
  padding: 4px 10px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--surface-muted);
  color: var(--muted);
  font-size: 0.68rem;
  font-weight: 600;
  cursor: pointer;
  transition: all 150ms ease;
}

.opt-pill.is-on {
  background: var(--accent-soft);
  border-color: rgba(0, 122, 255, 0.35);
  color: var(--ios-blue);
}

.opt-sep {
  width: 1px;
  height: 16px;
  background: var(--border);
  margin: 0 2px;
}

.canvas-holder {
  position: relative;
  flex: 1;
  min-width: 0;
  border-radius: 16px;
  overflow: hidden;
  border: 1px solid var(--border);
  background: #090e1a;
  box-shadow: inset 0 0 0 1px rgba(255, 255, 255, 0.05);
}

.thermal-canvas {
  width: 100%;
  height: auto;
  display: block;
}

.stage-hud {
  position: absolute;
  top: 12px;
  left: 12px;
  display: inline-flex;
  align-items: center;
  gap: 8px;
  padding: 5px 11px;
  border-radius: 999px;
  color: #f5f5f7;
  font-size: 0.68rem;
  pointer-events: none;
}

.sh-item strong {
  font-family: var(--font-pixel);
  font-size: 0.84rem;
  color: #7dd3fc;
  margin-right: 4px;
}

.sh-dot {
  width: 4px;
  height: 4px;
  border-radius: 50%;
  background: #30d158;
}

.cb-float {
  position: absolute;
  top: 12px;
  right: 12px;
  bottom: 12px;
  display: flex;
  flex-direction: column;
  align-items: center;
  justify-content: space-between;
  padding: 8px 6px;
  border-radius: 12px;
  color: #f5f5f7;
  font-family: var(--font-pixel);
  font-size: 0.72rem;
  pointer-events: none;
}

.cb-float .cb-bar {
  flex: 1;
  width: 8px;
  margin: 5px 0;
  border-radius: 999px;
}

.term-dots {
  display: inline-flex;
  align-items: center;
  gap: 5px;
}
.term-dots i {
  width: 8px;
  height: 8px;
  border-radius: 50%;
}
.td-r { background: #ff5f56; }
.td-y { background: #ffbd2e; }
.td-g { background: #27c93f; }
.term-dots .term-title { margin-left: 6px; }

.tl-tx { color: #7dd3fc; }
.tl-rx { color: #6ee7b7; }
.tl-cal { color: #fcd34d; }
.tl-err { color: #fca5a5; font-weight: 600; }
.pal-group { display: inline-flex; gap: 4px; }
.pal-btn {
  display: inline-flex;
  align-items: center;
  gap: 3px;
  padding: 2px 6px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--surface-muted);
  color: var(--ink-soft);
  font-size: 0.64rem;
  cursor: pointer;
}
.pal-btn.is-active { border-color: var(--ios-blue); color: var(--ios-blue); }
.pal-btn i { width: 10px; height: 7px; border-radius: 2px; }

.viewports { display: grid; grid-template-columns: 1fr; gap: 10px; }
.viewports.is-dual { grid-template-columns: 1fr 1fr; }
.vp-box { display: flex; flex-direction: column; gap: 5px; }
.vp-meta { display: flex; justify-content: space-between; font-size: 0.65rem; color: var(--muted); }
.thermal-row { display: flex; gap: 8px; align-items: stretch; }
.canvas-holder { position: relative; flex: 1; min-width: 0; }
.thermal-canvas { width: 100%; height: auto; display: block; border-radius: 10px; border: 1px solid var(--border); background: #0b1322; }
.cb-col { display: flex; flex-direction: column; justify-content: space-between; font-family: var(--font-pixel); font-size: 0.72rem; color: var(--muted); min-width: 34px; text-align: right; }
.cb-bar { flex: 1; width: 10px; margin: 3px 0 3px auto; border-radius: 999px; }

.probe-tip {
  position: absolute;
  display: flex;
  flex-direction: column;
  padding: 5px 8px;
  border-radius: 8px;
  color: #f5f5f7;
  font-size: 0.65rem;
  pointer-events: none;
}
.probe-tip strong { font-family: var(--font-pixel); font-size: 0.95rem; }

.arena-svg { width: 100%; height: auto; display: block; border-radius: 10px; border: 1px solid var(--border); cursor: crosshair; touch-action: none; }

.quick-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 6px; }
.speed-box { padding-top: 8px; border-top: 1px solid var(--border); display: flex; flex-direction: column; gap: 6px; }
.speed-head { display: flex; justify-content: space-between; font-size: 0.72rem; }

.hist-list { display: flex; flex-direction: column; gap: 6px; }
.hist-item {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 6px;
  padding: 7px 9px;
  border-radius: 10px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
}
.hist-item.is-active { border-color: rgba(52, 199, 89, 0.45); }
.hist-meta { display: flex; flex-direction: column; font-size: 0.66rem; color: var(--muted); }
.hist-meta strong { font-size: 0.72rem; color: var(--ink); }

.term-card {
  border-radius: 14px;
  overflow: hidden;
  background: #0d1422;
  border: 1px solid rgba(148, 179, 255, 0.18);
  color: #cbd5e1;
}
.term-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  padding: 7px 12px;
  background: rgba(255, 255, 255, 0.04);
  gap: 10px;
}
.term-toggle {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  border: none;
  background: transparent;
  color: #93c5fd;
  font-family: var(--font-mono);
  font-size: 0.72rem;
  font-weight: 600;
  cursor: pointer;
}
.term-count { color: #64748b; font-size: 0.66rem; }
.term-form { display: inline-flex; gap: 6px; }
.raw-inp {
  width: 240px;
  padding: 3px 8px;
  border-radius: 6px;
  border: 1px solid rgba(148, 179, 255, 0.25);
  background: rgba(0, 0, 0, 0.35);
  color: #f8fafc;
  font-family: var(--font-mono);
  font-size: 0.7rem;
}
.term-body {
  max-height: 96px;
  overflow-y: auto;
  padding: 6px 12px 9px;
  font-family: var(--font-mono);
  font-size: 0.68rem;
  line-height: 1.5;
}

@media (max-width: 1180px) {
  .bench-grid { grid-template-columns: 1fr; }
  .viewports.is-dual { grid-template-columns: 1fr; }
}
</style>
