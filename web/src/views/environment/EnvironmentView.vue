<template>
  <section class="env-page">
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
        <span class="env-kpi-sub tabular">+30s 预期: {{ fmtTemp(analysis.summary.forecastEndMean) }}</span>
      </article>
      <article class="hig-card env-kpi">
        <span class="env-kpi-label">相对湿度 RH</span>
        <strong class="env-kpi-val tabular is-cyan">
          {{ displayHumidity === null ? '缺测' : `${displayHumidity.toFixed(1)}%` }}
        </strong>
        <span class="env-kpi-sub">{{ isLiveMode ? `独立通道 · ${liveLatest.humidityQuality}` : 'DHT11 · EMA 平滑' }}</span>
      </article>
      <article class="hig-card env-kpi">
        <span class="env-kpi-label">光照度 BH1750</span>
        <strong class="env-kpi-val tabular">
          {{ displayLux === null ? '缺测' : `${displayLux} lx` }}
        </strong>
        <span class="env-kpi-sub">{{ isLiveMode ? `独立通道 · ${liveLatest.luxQuality}` : '与温度、湿度严格同轴' }}</span>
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
      <div class="hig-card chart-card" @mouseleave="hoverSlot = null">
        <div class="chart-card-head">
          <div class="chart-legend">
            <span class="legend-item"><i class="leg-dot leg-raw"></i>原始采样</span>
            <span class="legend-item"><i class="leg-dot leg-kf"></i>热感 Kalman</span>
            <span class="legend-item"><i class="leg-dot leg-fc50"></i>50% 核心</span>
            <span class="legend-item"><i class="leg-dot leg-fc95"></i>95% 边界</span>
            <span class="legend-item"><i class="leg-dot leg-miss"></i>信号中断</span>
          </div>
          <div class="chart-toggles">
            <button
              type="button"
              class="mini-toggle"
              :class="{ 'mini-toggle--on': useRtsSmooth }"
              title="非因果双向历史平滑（仅用于回顾分析，不代表实时前向精度）"
              @click="useRtsSmooth = !useRtsSmooth"
            >
              RTS 历史平滑
            </button>
            <button
              type="button"
              class="mini-toggle"
              :class="{ 'mini-toggle--on': showResiduals }"
              @click="showResiduals = !showResiduals"
            >
              残差毛刺
            </button>
            <button
              type="button"
              class="mini-toggle"
              :class="{ 'mini-toggle--on': showHindcast }"
              @click="showHindcast = !showHindcast"
            >
              历史回测轨
            </button>
            <span class="hig-badge" :class="envStreamBadgeClass">
              {{ envStreamBadgeText }}
            </span>
          </div>
        </div>

        <!-- Track 1: Temperature + Kalman + Dual-tier Forecast Fan -->
        <div class="canvas-wrap canvas-wrap--temp" ref="tempWrapRef">
          <canvas
            ref="tempCanvasRef"
            class="env-canvas"
            @mousemove="onTrackMove($event, tempWrapRef)"
          ></canvas>
          <div
            v-if="tooltipData"
            class="env-tooltip glass3d"
            :style="{ left: `${tooltipPos.x}px`, top: `${tooltipPos.y}px` }"
          >
            <div class="tip-title tabular">{{ tooltipData.title }}</div>
            <template v-if="tooltipData.isForecast">
              <div class="tip-row"><span>预期均值</span><strong class="tabular">{{ tooltipData.mean }}</strong></div>
              <div class="tip-row"><span>50% 核心</span><strong class="tabular">{{ tooltipData.range50 }}</strong></div>
              <div class="tip-row"><span>95% 范围</span><strong class="tabular">{{ tooltipData.range95 }}</strong></div>
            </template>
            <template v-else>
              <div class="tip-row"><span>原始</span><strong class="tabular">{{ tooltipData.raw }}</strong></div>
              <div class="tip-row"><span>{{ useRtsSmooth ? 'RTS平滑' : 'Kalman' }}</span><strong class="tabular">{{ tooltipData.kf }}</strong></div>
              <div class="tip-row"><span>湿度 RH</span><strong class="tabular">{{ tooltipData.rh }}</strong></div>
              <div class="tip-row"><span>斜率 v</span><strong class="tabular">{{ tooltipData.v }}</strong></div>
              <div class="tip-row"><span>S⁺ / S⁻</span><strong class="tabular">{{ tooltipData.cusum }}</strong></div>
              <div class="tip-row"><span>光照</span><strong class="tabular">{{ tooltipData.lux }}</strong></div>
            </template>
          </div>
        </div>

        <!-- Track 2: Synchronized CUSUM Drift Track -->
        <div class="subchart-head">
          <span>双侧 CUSUM 漂移轨（S⁺ 升温 / S⁻ 降温 vs 阈值 h）</span>
          <span class="tabular" style="color: var(--muted)">h = {{ params.hThresh.toFixed(2) }}</span>
        </div>
        <div class="canvas-wrap canvas-wrap--cusum" ref="cusumWrapRef">
          <canvas
            ref="cusumCanvasRef"
            class="env-canvas"
            @mousemove="onTrackMove($event, cusumWrapRef)"
          ></canvas>
        </div>

        <!-- Track 3: Synchronized Dual-Y BH1750 Lux + DHT11 Humidity Track -->
        <div class="subchart-head">
          <span>
            <i class="sub-dot sub-dot--lux"></i>BH1750 光照度 (lx)
            &nbsp;&nbsp;
            <i class="sub-dot sub-dot--rh"></i>DHT11 相对湿度 (RH %)
          </span>
          <span class="tabular" style="color: var(--muted)">双纵轴 · EMA 平滑</span>
        </div>
        <div class="canvas-wrap canvas-wrap--lux" ref="luxWrapRef">
          <canvas
            ref="luxCanvasRef"
            class="env-canvas"
            @mousemove="onTrackMove($event, luxWrapRef)"
          ></canvas>
        </div>
      </div>

      <aside class="env-sidebar">
        <div class="hig-card env-controls">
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
            <span class="slider-hint">拖动可实时移动中轨阈值线</span>
          </div>

          <div class="cusum-meters">
            <h3 class="meter-head">当前累计漂移量</h3>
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
        </div>

        <ConfigProvider :theme="antdTheme">
          <div class="hig-card ai-chat-card antx-wrap">
            <div class="ai-chat-head">
              <div class="ai-title-wrap">
                <OwlMascot :size="30" />
                <span class="ai-chat-name">Owl环境检测Bot</span>
              </div>
              <span class="ai-pill-status" :class="{ 'is-live': aiOnline }">
                {{ aiOnline ? '在线' : '本地预演' }}
              </span>
            </div>

            <div ref="chatFeedRef" class="ai-chat-feed" aria-live="polite">
              <Bubble
                v-for="msg in chatMessages"
                :key="msg.id"
                class="antx-bubble"
                :class="{ 'is-proactive': msg.proactive }"
                :placement="msg.role === 'user' ? 'end' : 'start'"
                :variant="msg.role === 'user' ? 'filled' : 'outlined'"
                :content="msg.proactive ? `【主动提醒】${msg.text}` : msg.text"
                :typing="msg.role === 'assistant' ? { step: 2, interval: 22 } : false"
              />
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
              @item-click="(info) => sendChatPrompt(info?.data?.label)"
            />

            <Sender
              v-model:value="chatInput"
              class="antx-sender"
              :loading="aiLoading"
              placeholder="问问 Owl环境检测Bot 当前环境…"
              @submit="onSenderSubmit"
            />
          </div>
        </ConfigProvider>
      </aside>
    </div>
  </section>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue'
import { ConfigProvider, theme as antdThemeTokens } from 'ant-design-vue'
import { Bubble, Prompts, Sender } from 'ant-design-x-vue'
import OwlMascot from '../../components/OwlMascot.vue'
import { requestEnvironmentAdvice } from '../../api/telemetryClient.js'
import { workbenchStore } from '../../stores/workbenchStore.js'
import { runKalmanCusum, seedEnvHistory } from './kalmanCusum.js'
import { buildLiveEnvSeries } from './liveEnvTransform.js'

const rawBuffer = ref(seedEnvHistory(120))
const liveBuffer = ref([])
const liveStreamMeta = reactive({ device: null, bootId: null })
const liveLatest = reactive({
  temp: null,
  humidity: null,
  lux: null,
  tempQuality: 'missing',
  humidityQuality: 'missing',
  luxQuality: 'missing',
})
const nowTickMs = ref(Date.now())
const isLiveMode = computed(() => liveBuffer.value.length > 0 || liveLatest.humidity !== null || liveLatest.lux !== null)
const isEnvStale = computed(() => isLiveMode.value && workbenchStore.lastEnvEventMs > 0 && nowTickMs.value - workbenchStore.lastEnvEventMs > 15000)
const isLiveActive = computed(() => isLiveMode.value && workbenchStore.streamStatus === 'open' && !isEnvStale.value)
const envStreamBadgeText = computed(() => {
  if (!isLiveMode.value) return 'SIM 实时流'
  if (workbenchStore.streamStatus !== 'open') return 'DISCONNECTED · 实测断流'
  if (isEnvStale.value) return 'STALE · 设备超时'
  return 'LIVE · 实测流'
})
const envStreamBadgeClass = computed(() => {
  if (!isLiveMode.value) return 'hig-badge--sim'
  return isLiveActive.value ? 'hig-badge--ok' : 'hig-badge--warn'
})
const displayHumidity = computed(() => (isLiveMode.value ? liveLatest.humidity : analysis.value.summary.latestHumidity))
const displayLux = computed(() => (isLiveMode.value ? liveLatest.lux : analysis.value.summary.latestLux))

watch(
  () => workbenchStore.liveEnvSeq,
  () => {
    nowTickMs.value = Date.now()
    const parsed = buildLiveEnvSeries(workbenchStore.liveEnvEvents, 120)
    liveStreamMeta.device = parsed.device
    liveStreamMeta.bootId = parsed.bootId
    liveLatest.temp = parsed.latestTemp
    liveLatest.humidity = parsed.latestHumidity
    liveLatest.lux = parsed.latestLux
    liveLatest.tempQuality = parsed.latestTempQuality
    liveLatest.humidityQuality = parsed.latestHumidityQuality
    liveLatest.luxQuality = parsed.latestLuxQuality
    liveBuffer.value = parsed.series
  },
  { immediate: true },
)
const useRtsSmooth = ref(Boolean(workbenchStore.settings.defaultRtsSmooth))
watch(
  () => workbenchStore.settings.defaultRtsSmooth,
  (val) => {
    useRtsSmooth.value = Boolean(val)
  },
)
const aiOnline = ref(false)
const aiLoading = ref(false)
const chatInput = ref('')
const chatFeedRef = ref(null)
const promptItems = [
  { key: 'comfort', label: '穿衣体感' },
  { key: 'humidity', label: '通风除湿' },
  { key: 'lighting', label: '护眼照明' },
  { key: 'forecast', label: '预测解读' },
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
let nextMsgId = 2

function nowTimeLabel() {
  const d = new Date()
  return `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`
}

const chatMessages = ref([
  {
    id: 1,
    role: 'assistant',
    time: nowTimeLabel(),
    text: '已接入本地 SIM 演示流与 +30s 预测数据（非实测传感器）。你可以直接问我穿衣、通风、照明或趋势变化。',
  },
])
const showHindcast = ref(true)
const showResiduals = ref(true)
const params = reactive({
  R: 0.45,
  Q: 0.015,
  kSlack: 0.18,
  hThresh: 1.6,
})

const tempCanvasRef = ref(null)
const cusumCanvasRef = ref(null)
const luxCanvasRef = ref(null)
const tempWrapRef = ref(null)
const cusumWrapRef = ref(null)
const luxWrapRef = ref(null)

const hoverSlot = ref(null)
const tooltipPos = reactive({ x: 16, y: 16 })

let tickTimer = null
let monitorTimer = null
let rafId = null
let pulsePhase = 0
let seqT = 120
let lastBaseline = null
let lastProactiveSig = ''
let isUnmounted = false

const prefersReducedMotion =
  typeof window !== 'undefined' &&
  window.matchMedia &&
  window.matchMedia('(prefers-reduced-motion: reduce)').matches

const analysis = computed(() =>
  runKalmanCusum(isLiveMode.value ? liveBuffer.value : rawBuffer.value, {
    R: params.R,
    Q: params.Q,
    kSlack: params.kSlack,
    hThresh: params.hThresh,
    forecastLen: 30,
  }),
)

const tooltipData = computed(() => {
  if (hoverSlot.value === null) return null
  const pts = analysis.value.points
  const fc = analysis.value.forecast
  const idx = hoverSlot.value

  if (idx >= 0 && idx < pts.length) {
    const p = pts[idx]
    const kfVal = useRtsSmooth.value ? p.smoothed : p.filtered
    const velVal = useRtsSmooth.value ? p.smoothedVelocity : p.velocity
    return {
      isForecast: false,
      title: `观测 · t = ${p.t}s`,
      raw: p.rawTemp === null ? '缺测 (INVALID)' : `${p.rawTemp.toFixed(2)} °C`,
      kf: kfVal === null ? '—' : `${kfVal.toFixed(2)} °C`,
      rh: p.humidity === null ? '缺测' : `${p.humidity.toFixed(1)}%`,
      v: `${velVal >= 0 ? '+' : ''}${velVal.toFixed(3)} °C/s`,
      cusum: `${(p.sPosPeak ?? p.sPos).toFixed(2)} / ${(p.sNegPeak ?? p.sNeg).toFixed(2)}`,
      lux: p.lux === null ? '缺测' : `${p.lux} lx`,
    }
  }

  const fIdx = idx - pts.length
  if (fIdx >= 0 && fIdx < fc.length) {
    const f = fc[fIdx]
    return {
      isForecast: true,
      title: `预测 · +${f.step}s (t = ${f.t}s)`,
      mean: `${f.mean.toFixed(2)} °C`,
      range50: `${f.lower50.toFixed(1)} ~ ${f.upper50.toFixed(1)} °C`,
      range95: `${f.lower.toFixed(1)} ~ ${f.upper.toFixed(1)} °C`,
    }
  }

  return null
})

function fmtTemp(v) {
  if (v === null || v === undefined || Number.isNaN(v)) return '—'
  return `${v.toFixed(2)} °C`
}

function buildLocalReply(prompt) {
  const s = analysis.value.summary
  const t = typeof s.latestTemp === 'number' ? s.latestTemp : null
  const fc = typeof s.forecastEndMean === 'number' ? s.forecastEndMean : t
  const rh = typeof s.latestHumidity === 'number' ? s.latestHumidity : null
  const lux = typeof s.latestLux === 'number' ? s.latestLux : null
  const vel = typeof s.latestVelocity === 'number' ? s.latestVelocity : 0
  const tempWarn = Number(workbenchStore.settings.tempWarnC) || 29
  const rhHigh = Number(workbenchStore.settings.rhHighPct) || 70
  const rhLow = Number(workbenchStore.settings.rhLowPct) || 35
  const q = prompt.trim()

  if (/穿衣|冷|热|体感|温度/.test(q)) {
    if (t === null) {
      return '[SIM·本地规则] 当前温度通道缺测或等待采样，暂无法判断穿衣体感。'
    }
    if (t >= tempWarn || (fc !== null && fc >= tempWarn + 1)) {
      return `[SIM·本地规则] 当前 ${t.toFixed(1)}°C，+30s 预计到 ${fc.toFixed(1)}°C，偏暖（高于阈值 ${tempWarn}°C）。建议穿轻薄透气衣物。`
    }
    if (t <= 18 || (fc !== null && fc <= 17)) {
      return `[SIM·本地规则] 当前 ${t.toFixed(1)}°C，+30s 预计到 ${fc.toFixed(1)}°C，偏凉。建议添置薄外套并避免冷风直吹。`
    }
    return `[SIM·本地规则] 当前 ${t.toFixed(1)}°C，预测在 ${fc.toFixed(1)}°C 附近，体感舒适。`
  }

  if (/通风|湿|干|除湿|加湿|空气/.test(q)) {
    if (rh === null) {
      return '[SIM·本地规则] 当前湿度通道缺测或等待采样，暂无法判断通风除湿需求。'
    }
    if (rh >= rhHigh) {
      return `[SIM·本地规则] 当前相对湿度 ${rh.toFixed(0)}%，高于预警线 ${rhHigh}%，偏潮湿。建议短时开窗通风或除湿。`
    }
    if (rh <= rhLow) {
      return `[SIM·本地规则] 当前相对湿度 ${rh.toFixed(0)}%，低于预警线 ${rhLow}%，空气偏干。建议补充饮水并开启加湿。`
    }
    return `[SIM·本地规则] 当前湿度 ${rh.toFixed(0)}%，处于 ${rhLow}%–${rhHigh}% 舒适区间。`
  }

  if (/灯|光|亮|护眼|照明|屏幕/.test(q)) {
    if (lux === null) {
      return '[SIM·本地规则] 当前光照通道缺测或等待采样，暂无法判断照明状态。'
    }
    if (lux >= 750) {
      return `[SIM·本地规则] 当前光照 ${lux} lx，偏强。长时间看屏幕建议略微遮光，减少眩光。`
    }
    if (lux < 200) {
      return `[SIM·本地规则] 当前光照 ${lux} lx，偏暗。建议补光至 300–500 lx，保护视力。`
    }
    return `[SIM·本地规则] 当前光照 ${lux} lx，属于适合阅读与办公的柔和亮度区间。`
  }

  if (/预测|趋势|告警|漂移|异常|cusum/.test(q)) {
    if (t === null || fc === null) {
      return `[SIM·本地规则] 当前有效温度样本不足，暂无法生成趋势预测（窗口内缺测 ${s.missingCount}s）。`
    }
    const dir = vel >= 0.02 ? '缓慢升温' : vel <= -0.02 ? '缓慢降温' : '基本平稳'
    return `[SIM·本地规则] 趋势呈${dir}（斜率 ${vel >= 0 ? '+' : ''}${vel.toFixed(3)}°C/s），+30s 预计 ${fc.toFixed(1)}°C；窗口内共触发 ${s.alertCount} 次 CUSUM 漂移告警、${s.missingCount}s 缺测。`
  }

  const tLabel = t === null ? '缺测' : `${t.toFixed(1)}°C`
  const rhLabel = rh === null ? '缺测' : `${rh.toFixed(0)}%`
  const luxLabel = lux === null ? '缺测' : `${lux} lx`
  const fcLabel = fc === null ? '—' : `${fc.toFixed(1)}°C`
  return `[SIM·本地规则] 当前 ${tLabel} · 湿度 ${rhLabel} · 光照 ${luxLabel}（+30s 预计 ${fcLabel}）。当前为本地演示规则回退，接入后端 DeepSeek 代理后可获得个性化建议。`
}

async function scrollChatToBottom() {
  await nextTick()
  if (chatFeedRef.value) {
    chatFeedRef.value.scrollTop = chatFeedRef.value.scrollHeight
  }
}

async function sendChatPrompt(text) {
  const prompt = String(text || '').trim()
  if (!prompt || aiLoading.value) return

  chatMessages.value.push({
    id: nextMsgId++,
    role: 'user',
    time: nowTimeLabel(),
    text: prompt,
  })
  await scrollChatToBottom()

  aiLoading.value = true
  const s = analysis.value.summary
  try {
    const data = await requestEnvironmentAdvice({
      source: 'SIM',
      capturedAt: new Date().toISOString(),
      prompt,
      temp: s.latestTemp,
      humidity: s.latestHumidity,
      lux: s.latestLux,
      velocity: s.latestVelocity,
      forecastTemp: s.forecastEndMean,
      cusumAlerts: s.alertCount,
      missingSeconds: s.missingCount,
    })
    if (isUnmounted) return
    if (typeof data?.reply === 'string' && data.reply.trim()) {
      aiOnline.value = true
      chatMessages.value.push({
        id: nextMsgId++,
        role: 'assistant',
        time: nowTimeLabel(),
        text: data.reply.trim(),
      })
    } else if (Array.isArray(data?.items) && data.items.length > 0) {
      aiOnline.value = true
      chatMessages.value.push({
        id: nextMsgId++,
        role: 'assistant',
        time: nowTimeLabel(),
        text: data.items.map((i) => `${i.category}：${i.text}`).join(' '),
      })
    } else {
      aiOnline.value = false
      chatMessages.value.push({
        id: nextMsgId++,
        role: 'assistant',
        time: nowTimeLabel(),
        text: buildLocalReply(prompt),
      })
    }
  } catch {
    if (isUnmounted) return
    aiOnline.value = false
    chatMessages.value.push({
      id: nextMsgId++,
      role: 'assistant',
      time: nowTimeLabel(),
      text: buildLocalReply(prompt),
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
  sendChatPrompt(text)
}

function captureBaseline() {
  const s = analysis.value.summary
  return {
    temp: typeof s.latestTemp === 'number' ? s.latestTemp : null,
    humidity: typeof s.latestHumidity === 'number' ? s.latestHumidity : null,
    lux: typeof s.latestLux === 'number' ? s.latestLux : null,
    alertCount: s.alertCount ?? 0,
  }
}

async function checkProactiveAlert() {
  if (aiLoading.value || isUnmounted) return
  const s = analysis.value.summary
  if (!lastBaseline) {
    lastBaseline = captureBaseline()
    return
  }

  const curTemp = typeof s.latestTemp === 'number' ? s.latestTemp : null
  const curRh = typeof s.latestHumidity === 'number' ? s.latestHumidity : null
  const curLux = typeof s.latestLux === 'number' ? s.latestLux : null
  const vel = typeof s.latestVelocity === 'number' ? s.latestVelocity : 0
  const alerts = s.alertCount ?? 0

  const reasons = []
  if (curTemp !== null && lastBaseline.temp !== null) {
    const dT = curTemp - lastBaseline.temp
    if (Math.abs(dT) >= 1.5) {
      reasons.push(`温度${dT > 0 ? '骤升' : '骤降'} ${Math.abs(dT).toFixed(1)}°C`)
    }
  } else if (curTemp !== null && lastBaseline.temp === null) {
    lastBaseline.temp = curTemp
  }

  if (curRh !== null && lastBaseline.humidity !== null) {
    const dRh = curRh - lastBaseline.humidity
    if (Math.abs(dRh) >= 8) {
      reasons.push(`湿度${dRh > 0 ? '上升' : '下降'} ${Math.abs(dRh).toFixed(0)}%`)
    }
  } else if (curRh !== null && lastBaseline.humidity === null) {
    lastBaseline.humidity = curRh
  }

  if (curLux !== null && lastBaseline.lux !== null) {
    const dLux = curLux - lastBaseline.lux
    if (Math.abs(dLux) >= 220) {
      reasons.push(`光照${dLux > 0 ? '激增' : '骤暗'} ${Math.abs(Math.round(dLux))} lx`)
    }
  } else if (curLux !== null && lastBaseline.lux === null) {
    lastBaseline.lux = curLux
  }

  if (curTemp !== null && Math.abs(vel) >= 0.08) {
    reasons.push(`${vel >= 0 ? '升温速率' : '降温速率'}达 ${vel >= 0 ? '+' : ''}${vel.toFixed(3)}°C/s`)
  }
  if (alerts > lastBaseline.alertCount) {
    reasons.push(`新增 ${alerts - lastBaseline.alertCount} 次 CUSUM 漂移告警`)
  }

  if (reasons.length === 0) {
    lastProactiveSig = ''
    return
  }

  const sig = reasons.join('|')
  if (sig === lastProactiveSig) return
  lastProactiveSig = sig

  lastBaseline = captureBaseline()
  const summaryReason = reasons.join('，')
  const prompt = `检测到剧烈环境变化：${summaryReason}。请给出简洁实用的生活提醒。`

  aiLoading.value = true
  try {
    const data = await requestEnvironmentAdvice({
      source: 'SIM',
      capturedAt: new Date().toISOString(),
      prompt,
      temp: s.latestTemp,
      humidity: s.latestHumidity,
      lux: s.latestLux,
      velocity: s.latestVelocity,
      forecastTemp: s.forecastEndMean,
      cusumAlerts: s.alertCount,
      missingSeconds: s.missingCount,
    })
    if (isUnmounted) return
    const replyText =
      typeof data?.reply === 'string' && data.reply.trim()
        ? data.reply.trim()
        : `检测到剧烈变化：${summaryReason}。${buildLocalReply(summaryReason)}`
    if (typeof data?.reply === 'string' && data.reply.trim()) {
      aiOnline.value = true
    } else {
      aiOnline.value = false
    }
    chatMessages.value.push({
      id: nextMsgId++,
      role: 'assistant',
      proactive: true,
      time: nowTimeLabel(),
      text: replyText,
    })
    workbenchStore.showToast(`[SIM] 环境主动提醒：${summaryReason}`)
  } catch {
    if (isUnmounted) return
    aiOnline.value = false
    chatMessages.value.push({
      id: nextMsgId++,
      role: 'assistant',
      proactive: true,
      time: nowTimeLabel(),
      text: `检测到剧烈变化：${summaryReason}。${buildLocalReply(summaryReason)}`,
    })
    workbenchStore.showToast(`[SIM] 环境主动提醒：${summaryReason}`)
  } finally {
    if (!isUnmounted) {
      aiLoading.value = false
      await scrollChatToBottom()
    }
  }
}

function pushNextSample() {
  const last = rawBuffer.value[rawBuffer.value.length - 1]
  const prevTemp = last && typeof last.temp === 'number' ? last.temp : 23.2
  const prevLux = last && typeof last.lux === 'number' ? last.lux : 340
  const prevRh = last && typeof last.humidity === 'number' ? last.humidity : 52

  const target = 24.4 + Math.sin(seqT / 15) * 0.45
  const nextTemp = Number((prevTemp + (target - prevTemp) * 0.14 + Math.sin(seqT * 1.9) * 0.12).toFixed(2))
  const nextLux = Math.max(0, Math.round(520 + Math.sin(seqT / 7) * 90 + Math.cos(seqT * 1.5) * 16))
  const targetRh = 51.5 - Math.sin(seqT / 15) * 2.2
  const nextRh = Number(Math.max(5, Math.min(99, prevRh + (targetRh - prevRh) * 0.14 + Math.cos(seqT * 1.4) * 0.4)).toFixed(1))
  const sample = { t: seqT, temp: nextTemp, lux: nextLux, humidity: nextRh, missing: false, label: null }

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
  const h = Math.max(90, Math.floor(rect.height))
  if (canvas.width !== w * dpr || canvas.height !== h * dpr) {
    canvas.width = w * dpr
    canvas.height = h * dpr
  }
  const ctx = canvas.getContext('2d')
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  return { ctx, w, h }
}

function traceSmoothSegment(ctx, seg) {
  const n = seg.length
  if (n === 0) return
  ctx.moveTo(seg[0].x, seg[0].y)
  if (n === 1) {
    ctx.lineTo(seg[0].x + 0.1, seg[0].y)
    return
  }
  if (n === 2) {
    ctx.lineTo(seg[1].x, seg[1].y)
    return
  }
  // Fritsch-Carlson monotone cubic Hermite interpolation (zero overshoot)
  const d = new Array(n - 1)
  const dx = new Array(n - 1)
  for (let i = 0; i < n - 1; i += 1) {
    dx[i] = seg[i + 1].x - seg[i].x
    d[i] = Math.abs(dx[i]) > 1e-6 ? (seg[i + 1].y - seg[i].y) / dx[i] : 0
  }
  const m = new Array(n)
  m[0] = d[0]
  m[n - 1] = d[n - 2]
  for (let i = 1; i < n - 1; i += 1) {
    if (d[i - 1] * d[i] <= 0) {
      m[i] = 0
    } else {
      m[i] = (d[i - 1] + d[i]) * 0.5
    }
  }
  for (let i = 0; i < n - 1; i += 1) {
    if (d[i] === 0) {
      m[i] = 0
      m[i + 1] = 0
    } else {
      const a = m[i] / d[i]
      const b = m[i + 1] / d[i]
      const s = a * a + b * b
      if (s > 9) {
        const t = 3 / Math.sqrt(s)
        m[i] = t * a * d[i]
        m[i + 1] = t * b * d[i]
      }
    }
  }
  for (let i = 0; i < n - 1; i += 1) {
    const h = dx[i] / 3
    ctx.bezierCurveTo(
      seg[i].x + h,
      seg[i].y + m[i] * h,
      seg[i + 1].x - h,
      seg[i + 1].y - m[i + 1] * h,
      seg[i + 1].x,
      seg[i + 1].y,
    )
  }
}

function drawPillTag(ctx, x, y, text, bg, fg) {
  ctx.save()
  ctx.font = '600 10px -apple-system, BlinkMacSystemFont, sans-serif'
  const tw = ctx.measureText(text).width
  const pw = tw + 12
  const ph = 18
  const px = x - pw / 2
  ctx.fillStyle = bg
  ctx.beginPath()
  ctx.roundRect(px, y, pw, ph, 9)
  ctx.fill()
  ctx.fillStyle = fg
  ctx.textAlign = 'center'
  ctx.textBaseline = 'middle'
  ctx.fillText(text, x, y + ph / 2 + 0.5)
  ctx.restore()
}

function onTrackMove(ev, wrapEl) {
  const wrap = wrapEl || tempWrapRef.value
  if (!wrap) return
  const rect = wrap.getBoundingClientRect()
  const x = ev.clientX - rect.left
  const padL = 48
  const padR = 38
  const plotW = Math.max(1, rect.width - padL - padR)
  const totalSlots = analysis.value.points.length + analysis.value.forecast.length
  const ratio = (x - padL) / plotW
  const idx = Math.round(ratio * (totalSlots - 1))
  if (idx >= 0 && idx < totalSlots) {
    hoverSlot.value = idx
    const tempRect = tempWrapRef.value?.getBoundingClientRect()
    const maxW = tempRect ? tempRect.width : rect.width
    const relX = ev.clientX - (tempRect ? tempRect.left : rect.left)
    tooltipPos.x = Math.min(Math.max(12, relX + 16), maxW - 196)
    tooltipPos.y = 14
  } else {
    hoverSlot.value = null
  }
}

function drawCharts() {
  const isDark = workbenchStore.theme === 'dark'
  const gridColor = isDark ? 'rgba(255,255,255,0.08)' : 'rgba(15,23,42,0.08)'
  const textColor = isDark ? '#a1a1aa' : '#6e6e73'

  const pts = analysis.value.points
  const fc = analysis.value.forecast
  const hindcasts = analysis.value.hindcasts || []
  const total = pts.length + fc.length
  const padL = 48
  const padR = 38

  // ===== Track 1: Temperature + Kalman + Two-Tier Fan Chart =====
  const tc = setupCanvas(tempCanvasRef.value, tempWrapRef.value)
  if (tc && total > 1) {
    const { ctx, w, h } = tc
    ctx.clearRect(0, 0, w, h)
    const padT = 28
    const padB = 24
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
    minT -= span * 0.14
    maxT += span * 0.14

    const xOf = (idx) => padL + (idx / (total - 1)) * plotW
    const yOf = (val) => padT + (1 - (val - minT) / (maxT - minT)) * plotH

    // Grid
    ctx.strokeStyle = gridColor
    ctx.lineWidth = 1
    ctx.fillStyle = textColor
    ctx.font = '11px "MiSans", -apple-system, sans-serif'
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

    // Missing hatched bands with top chip
    let gapStart = null
    for (let i = 0; i <= pts.length; i += 1) {
      const isMiss = i < pts.length && pts[i].missing
      if (isMiss && gapStart === null) gapStart = i
      if (!isMiss && gapStart !== null) {
        const x1 = xOf(gapStart)
        const x2 = xOf(Math.max(gapStart, i - 1)) + Math.max(4, plotW / total)
        ctx.save()
        ctx.fillStyle = 'rgba(255, 59, 48, 0.11)'
        ctx.fillRect(x1, padT, x2 - x1, plotH)
        ctx.beginPath()
        ctx.rect(x1, padT, x2 - x1, plotH)
        ctx.clip()
        ctx.strokeStyle = 'rgba(255, 59, 48, 0.28)'
        ctx.beginPath()
        for (let sx = x1 - plotH; sx < x2 + plotH; sx += 9) {
          ctx.moveTo(sx, padT)
          ctx.lineTo(sx + plotH, padT + plotH)
        }
        ctx.stroke()
        ctx.restore()
        drawPillTag(ctx, (x1 + x2) / 2, padT - 22, '信号中断', 'rgba(255,59,48,0.18)', isDark ? '#ff9b95' : '#b81911')
        gapStart = null
      }
    }

    // CUSUM changepoint anchor lines & spaced labels
    let lastTagX = -100
    for (let i = 0; i < pts.length; i += 1) {
      if (pts[i].cusumDir) {
        const x = xOf(i)
        const isUp = pts[i].cusumDir === 'up'
        ctx.save()
        ctx.setLineDash([3, 3])
        ctx.strokeStyle = isUp ? 'rgba(255, 149, 0, 0.6)' : 'rgba(10, 132, 255, 0.6)'
        ctx.lineWidth = 1.2
        ctx.beginPath()
        ctx.moveTo(x, padT)
        ctx.lineTo(x, padT + plotH)
        ctx.stroke()
        ctx.restore()
        if (x - lastTagX > 66) {
          drawPillTag(
            ctx,
            x,
            padT - 22,
            isUp ? '升温拐点' : '降温拐点',
            isUp ? 'rgba(255,149,0,0.2)' : 'rgba(10,132,255,0.2)',
            isUp ? (isDark ? '#ffc566' : '#a85200') : (isDark ? '#8bc9ff' : '#0056b3'),
          )
          lastTagX = x
        }
      }
    }

    // Historical hindcasts overlay
    if (showHindcast.value && hindcasts.length > 0) {
      ctx.save()
      ctx.setLineDash([4, 4])
      ctx.strokeStyle = isDark ? 'rgba(167, 139, 250, 0.45)' : 'rgba(124, 58, 237, 0.36)'
      ctx.lineWidth = 1.3
      for (const hc of hindcasts) {
        const startPt = pts[hc.startIndex]
        if (!startPt || startPt.filtered === null) continue
        ctx.beginPath()
        ctx.moveTo(xOf(hc.startIndex), yOf(startPt.filtered))
        for (const hp of hc.points) {
          if (hp.idx >= pts.length) break
          ctx.lineTo(xOf(hp.idx), yOf(hp.value))
        }
        ctx.stroke()
      }
      ctx.restore()
    }

    // Forecast separator
    const splitIdx = pts.length - 1
    const splitX = xOf(splitIdx)
    const splitVal = pts[splitIdx]?.filtered ?? (fc[0] ? fc[0].mean : 24)
    ctx.save()
    ctx.setLineDash([4, 4])
    ctx.strokeStyle = isDark ? 'rgba(255,255,255,0.28)' : 'rgba(15,23,42,0.22)'
    ctx.beginPath()
    ctx.moveTo(splitX, padT)
    ctx.lineTo(splitX, padT + plotH)
    ctx.stroke()
    ctx.restore()

    // Two-tier forecast fan chart (Rule of Two: 95% outer + 50% core)
    if (fc.length > 0) {
      // Outer 95% fill
      ctx.beginPath()
      ctx.moveTo(splitX, yOf(splitVal))
      for (let i = 0; i < fc.length; i += 1) ctx.lineTo(xOf(pts.length + i), yOf(fc[i].upper))
      for (let i = fc.length - 1; i >= 0; i -= 1) ctx.lineTo(xOf(pts.length + i), yOf(fc[i].lower))
      ctx.closePath()
      ctx.fillStyle = isDark ? 'rgba(10, 132, 255, 0.14)' : 'rgba(0, 122, 255, 0.11)'
      ctx.fill()

      // Outer 95% dashed boundary strokes
      ctx.save()
      ctx.setLineDash([3, 3])
      ctx.strokeStyle = isDark ? 'rgba(10, 132, 255, 0.42)' : 'rgba(0, 122, 255, 0.34)'
      ctx.lineWidth = 1
      ctx.beginPath()
      ctx.moveTo(splitX, yOf(splitVal))
      for (let i = 0; i < fc.length; i += 1) ctx.lineTo(xOf(pts.length + i), yOf(fc[i].upper))
      ctx.moveTo(splitX, yOf(splitVal))
      for (let i = 0; i < fc.length; i += 1) ctx.lineTo(xOf(pts.length + i), yOf(fc[i].lower))
      ctx.stroke()
      ctx.restore()

      // Inner 50% core fill
      ctx.beginPath()
      ctx.moveTo(splitX, yOf(splitVal))
      for (let i = 0; i < fc.length; i += 1) ctx.lineTo(xOf(pts.length + i), yOf(fc[i].upper50))
      for (let i = fc.length - 1; i >= 0; i -= 1) ctx.lineTo(xOf(pts.length + i), yOf(fc[i].lower50))
      ctx.closePath()
      ctx.fillStyle = isDark ? 'rgba(10, 132, 255, 0.28)' : 'rgba(0, 122, 255, 0.22)'
      ctx.fill()
    }

    // Build continuous valid segments for Kalman / RTS smooth spline
    const segments = []
    let curSeg = []
    for (let i = 0; i < pts.length; i += 1) {
      const p = pts[i]
      const val = useRtsSmooth.value ? p.smoothed : p.filtered
      if (p.missing || val === null) {
        if (curSeg.length > 0) {
          segments.push(curSeg)
          curSeg = []
        }
        continue
      }
      curSeg.push({ x: xOf(i), y: yOf(val) })
    }
    if (curSeg.length > 0) segments.push(curSeg)

    // Temperature-mapped vertical linear gradient
    const thermalGrad = ctx.createLinearGradient(0, padT, 0, padT + plotH)
    thermalGrad.addColorStop(0, '#ff453a')
    thermalGrad.addColorStop(0.38, '#ff9500')
    thermalGrad.addColorStop(0.7, '#30b0c7')
    thermalGrad.addColorStop(1, '#007aff')

    const areaGrad = ctx.createLinearGradient(0, padT, 0, padT + plotH)
    areaGrad.addColorStop(0, isDark ? 'rgba(255, 149, 0, 0.24)' : 'rgba(255, 149, 0, 0.2)')
    areaGrad.addColorStop(0.55, isDark ? 'rgba(10, 132, 255, 0.12)' : 'rgba(0, 122, 255, 0.1)')
    areaGrad.addColorStop(1, 'rgba(0, 122, 255, 0.0)')

    // Area fills under valid segments
    for (const seg of segments) {
      if (seg.length < 2) continue
      ctx.beginPath()
      traceSmoothSegment(ctx, seg)
      ctx.lineTo(seg[seg.length - 1].x, padT + plotH)
      ctx.lineTo(seg[0].x, padT + plotH)
      ctx.closePath()
      ctx.fillStyle = areaGrad
      ctx.fill()
    }

    // Raw residual whiskers + translucent dots
    for (let i = 0; i < pts.length; i += 1) {
      const p = pts[i]
      if (p.rawTemp === null) continue
      const x = xOf(i)
      const yr = yOf(p.rawTemp)
      if (showResiduals.value && p.filtered !== null) {
        const yf = yOf(p.filtered)
        ctx.strokeStyle = isDark ? 'rgba(255,255,255,0.22)' : 'rgba(60,60,67,0.22)'
        ctx.lineWidth = 1
        ctx.beginPath()
        ctx.moveTo(x, yr)
        ctx.lineTo(x, yf)
        ctx.stroke()
      }
      ctx.fillStyle = isDark ? 'rgba(255,255,255,0.42)' : 'rgba(60,60,67,0.4)'
      ctx.beginPath()
      ctx.arc(x, yr, 2.2, 0, Math.PI * 2)
      ctx.fill()
    }

    // Smooth Kalman thermal curve
    ctx.strokeStyle = thermalGrad
    ctx.lineWidth = 2.8
    ctx.lineCap = 'round'
    ctx.lineJoin = 'round'
    for (const seg of segments) {
      ctx.beginPath()
      traceSmoothSegment(ctx, seg)
      ctx.stroke()
    }

    // Forecast mean dashed curve + pulsing endpoints
    if (fc.length > 0) {
      ctx.save()
      ctx.setLineDash([6, 4])
      ctx.beginPath()
      ctx.moveTo(splitX, yOf(splitVal))
      for (let i = 0; i < fc.length; i += 1) ctx.lineTo(xOf(pts.length + i), yOf(fc[i].mean))
      ctx.strokeStyle = '#0a84ff'
      ctx.lineWidth = 2.3
      ctx.stroke()
      ctx.restore()

      const pulse = prefersReducedMotion ? 1 : 0.72 + Math.sin(pulsePhase) * 0.28
      const endX = xOf(pts.length + fc.length - 1)
      const endY = yOf(fc[fc.length - 1].mean)

      ctx.fillStyle = `rgba(10, 132, 255, ${0.22 * pulse})`
      ctx.beginPath()
      ctx.arc(splitX, yOf(splitVal), 8 + pulse * 3, 0, Math.PI * 2)
      ctx.fill()
      ctx.fillStyle = '#0a84ff'
      ctx.beginPath()
      ctx.arc(splitX, yOf(splitVal), 4.2, 0, Math.PI * 2)
      ctx.fill()
      ctx.strokeStyle = '#ffffff'
      ctx.lineWidth = 1.6
      ctx.stroke()

      ctx.fillStyle = `rgba(10, 132, 255, ${0.2 * pulse})`
      ctx.beginPath()
      ctx.arc(endX, endY, 7 + pulse * 2.5, 0, Math.PI * 2)
      ctx.fill()
      ctx.fillStyle = '#0a84ff'
      ctx.beginPath()
      ctx.arc(endX, endY, 3.6, 0, Math.PI * 2)
      ctx.fill()
    }

    // Hover Lollipop indicator
    if (hoverSlot.value !== null && hoverSlot.value < total) {
      const hx = xOf(hoverSlot.value)
      ctx.save()
      ctx.setLineDash([3, 3])
      ctx.strokeStyle = isDark ? 'rgba(255,255,255,0.45)' : 'rgba(0,122,255,0.5)'
      ctx.lineWidth = 1.2
      ctx.beginPath()
      ctx.moveTo(hx, padT)
      ctx.lineTo(hx, padT + plotH)
      ctx.stroke()
      ctx.restore()

      let hy = null
      if (hoverSlot.value < pts.length && pts[hoverSlot.value].filtered !== null) {
        hy = yOf(pts[hoverSlot.value].filtered)
      } else if (hoverSlot.value >= pts.length) {
        hy = yOf(fc[hoverSlot.value - pts.length].mean)
      }
      if (hy !== null) {
        ctx.fillStyle = 'rgba(0, 122, 255, 0.24)'
        ctx.beginPath()
        ctx.arc(hx, hy, 9, 0, Math.PI * 2)
        ctx.fill()
        ctx.fillStyle = '#0a84ff'
        ctx.beginPath()
        ctx.arc(hx, hy, 4.5, 0, Math.PI * 2)
        ctx.fill()
        ctx.strokeStyle = '#ffffff'
        ctx.lineWidth = 2
        ctx.stroke()
      }
    }

    // X labels
    ctx.fillStyle = textColor
    ctx.textAlign = 'center'
    ctx.textBaseline = 'top'
    ctx.font = '11px "MiSans", -apple-system, sans-serif'
    ctx.fillText('观测窗口', padL + (pts.length / total) * plotW * 0.5, padT + plotH + 6)
    ctx.fillText('+30s 双层概率扇形预测', splitX + (fc.length / total) * plotW * 0.5, padT + plotH + 6)
  }

  // ===== Track 2: Synchronized CUSUM Drift Track =====
  const cc = setupCanvas(cusumCanvasRef.value, cusumWrapRef.value)
  if (cc && total > 1) {
    const { ctx, w, h } = cc
    ctx.clearRect(0, 0, w, h)
    const padT = 12
    const padB = 14
    const plotW = w - padL - padR
    const plotH = h - padT - padB
    const xOf = (idx) => padL + (idx / (total - 1)) * plotW

    const maxPeak = Math.max(
      params.hThresh * 1.35,
      ...pts.map((p) => Math.max(p.sPosPeak ?? p.sPos, p.sNegPeak ?? p.sNeg)),
    )
    const yOf = (val) => padT + (1 - Math.min(val, maxPeak) / maxPeak) * plotH
    const hy = yOf(params.hThresh)

    // Highlight exceed zone above h
    ctx.fillStyle = 'rgba(255, 59, 48, 0.08)'
    ctx.fillRect(padL, padT, plotW, Math.max(0, hy - padT))

    // Threshold line h
    ctx.save()
    ctx.setLineDash([5, 4])
    ctx.strokeStyle = 'rgba(255, 59, 48, 0.72)'
    ctx.lineWidth = 1.2
    ctx.beginPath()
    ctx.moveTo(padL, hy)
    ctx.lineTo(w - padR, hy)
    ctx.stroke()
    ctx.restore()

    ctx.fillStyle = textColor
    ctx.font = '10px "MiSans", -apple-system, sans-serif'
    ctx.textAlign = 'right'
    ctx.fillText(`h ${params.hThresh.toFixed(1)}`, padL - 6, hy + 3)
    ctx.fillText('0', padL - 6, padT + plotH)

    // S+ fill & curve
    ctx.beginPath()
    ctx.moveTo(xOf(0), padT + plotH)
    for (let i = 0; i < pts.length; i += 1) ctx.lineTo(xOf(i), yOf(pts[i].sPosPeak ?? pts[i].sPos))
    ctx.lineTo(xOf(pts.length - 1), padT + plotH)
    ctx.closePath()
    ctx.fillStyle = 'rgba(255, 149, 0, 0.16)'
    ctx.fill()

    ctx.beginPath()
    for (let i = 0; i < pts.length; i += 1) {
      const x = xOf(i)
      const y = yOf(pts[i].sPosPeak ?? pts[i].sPos)
      if (i === 0) ctx.moveTo(x, y)
      else ctx.lineTo(x, y)
    }
    ctx.strokeStyle = '#ff9500'
    ctx.lineWidth = 1.8
    ctx.stroke()

    // S- curve
    ctx.beginPath()
    for (let i = 0; i < pts.length; i += 1) {
      const x = xOf(i)
      const y = yOf(pts[i].sNegPeak ?? pts[i].sNeg)
      if (i === 0) ctx.moveTo(x, y)
      else ctx.lineTo(x, y)
    }
    ctx.strokeStyle = '#0a84ff'
    ctx.lineWidth = 1.6
    ctx.stroke()

    if (hoverSlot.value !== null && hoverSlot.value < total) {
      const hx = xOf(hoverSlot.value)
      ctx.save()
      ctx.setLineDash([3, 3])
      ctx.strokeStyle = isDark ? 'rgba(255,255,255,0.4)' : 'rgba(0,122,255,0.45)'
      ctx.beginPath()
      ctx.moveTo(hx, padT)
      ctx.lineTo(hx, padT + plotH)
      ctx.stroke()
      ctx.restore()
    }
  }

  // ===== Track 3: Synchronized Dual-Y BH1750 Lux + DHT11 Humidity Track =====
  const lc = setupCanvas(luxCanvasRef.value, luxWrapRef.value)
  if (lc && total > 1) {
    const { ctx, w, h } = lc
    ctx.clearRect(0, 0, w, h)
    const padT = 10
    const padB = 16
    const plotW = w - padL - padR
    const plotH = h - padT - padB
    const maxLux = Math.max(1000, ...pts.map((p) => p.luxSmooth ?? p.lux ?? 0))
    const xOf = (idx) => padL + (idx / (total - 1)) * plotW
    const yLux = (val) => padT + (1 - val / maxLux) * plotH
    const yRh = (val) => padT + (1 - Math.max(0, Math.min(100, val)) / 100) * plotH

    ctx.strokeStyle = gridColor
    ctx.beginPath()
    ctx.moveTo(padL, padT + plotH)
    ctx.lineTo(w - padR, padT + plotH)
    ctx.stroke()

    ctx.fillStyle = textColor
    ctx.font = '10px "MiSans", -apple-system, sans-serif'
    ctx.textAlign = 'right'
    ctx.fillText(`${Math.round(maxLux)}`, padL - 6, padT + 8)
    ctx.fillText('0', padL - 6, padT + plotH)

    // Right axis labels for RH %
    ctx.fillStyle = isDark ? '#7dd3fc' : '#0284c7'
    ctx.textAlign = 'left'
    ctx.fillText('100%', w - padR + 4, padT + 8)
    ctx.fillText('0%', w - padR + 4, padT + plotH)

    const luxGrad = ctx.createLinearGradient(0, padT, 0, padT + plotH)
    luxGrad.addColorStop(0, 'rgba(255, 196, 46, 0.28)')
    luxGrad.addColorStop(1, 'rgba(255, 149, 0, 0.02)')

    const luxSegs = []
    let curLux = []
    for (let i = 0; i < pts.length; i += 1) {
      const lv = pts[i].luxSmooth ?? pts[i].lux
      if (lv === null) {
        if (curLux.length > 0) {
          luxSegs.push(curLux)
          curLux = []
        }
        continue
      }
      curLux.push({ x: xOf(i), y: yLux(lv) })
    }
    if (curLux.length > 0) luxSegs.push(curLux)

    for (const seg of luxSegs) {
      if (seg.length >= 2) {
        ctx.beginPath()
        traceSmoothSegment(ctx, seg)
        ctx.lineTo(seg[seg.length - 1].x, padT + plotH)
        ctx.lineTo(seg[0].x, padT + plotH)
        ctx.closePath()
        ctx.fillStyle = luxGrad
        ctx.fill()
      }
      ctx.beginPath()
      traceSmoothSegment(ctx, seg)
      ctx.strokeStyle = '#ff9f0a'
      ctx.lineWidth = 2
      ctx.stroke()
    }

    // Humidity smooth curve (RH %)
    const rhSegs = []
    let curRh = []
    for (let i = 0; i < pts.length; i += 1) {
      const rv = pts[i].humiditySmooth ?? pts[i].humidity
      if (rv === null || rv === undefined) {
        if (curRh.length > 0) {
          rhSegs.push(curRh)
          curRh = []
        }
        continue
      }
      curRh.push({ x: xOf(i), y: yRh(rv) })
    }
    if (curRh.length > 0) rhSegs.push(curRh)

    for (const seg of rhSegs) {
      ctx.beginPath()
      traceSmoothSegment(ctx, seg)
      ctx.strokeStyle = isDark ? '#38bdf8' : '#0ea5e9'
      ctx.lineWidth = 2.1
      ctx.stroke()
    }

    if (hoverSlot.value !== null && hoverSlot.value < total) {
      const hx = xOf(hoverSlot.value)
      ctx.save()
      ctx.setLineDash([3, 3])
      ctx.strokeStyle = isDark ? 'rgba(255,255,255,0.4)' : 'rgba(0,122,255,0.45)'
      ctx.beginPath()
      ctx.moveTo(hx, padT)
      ctx.lineTo(hx, padT + plotH)
      ctx.stroke()
      ctx.restore()
    }
  }
}

function animatePulse() {
  pulsePhase += 0.06
  drawCharts()
  rafId = requestAnimationFrame(animatePulse)
}

watch([analysis, () => workbenchStore.theme, hoverSlot, showHindcast, showResiduals, useRtsSmooth], () => {
  drawCharts()
})

onMounted(() => {
  drawCharts()
  window.addEventListener('resize', drawCharts)
  lastBaseline = captureBaseline()
  tickTimer = setInterval(() => {
    pushNextSample()
  }, 1000)
  monitorTimer = setInterval(() => {
    checkProactiveAlert()
  }, 10000)
  if (!prefersReducedMotion) {
    rafId = requestAnimationFrame(animatePulse)
  }
})

onBeforeUnmount(() => {
  isUnmounted = true
  window.removeEventListener('resize', drawCharts)
  if (tickTimer) {
    clearInterval(tickTimer)
    tickTimer = null
  }
  if (monitorTimer) {
    clearInterval(monitorTimer)
    monitorTimer = null
  }
  if (rafId !== null) {
    cancelAnimationFrame(rafId)
    rafId = null
  }
})
</script>

<style scoped>
.env-page {
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.env-kpis {
  display: grid;
  grid-template-columns: repeat(5, minmax(0, 1fr));
  gap: 12px;
}

.env-kpi {
  padding: 13px 15px;
  display: flex;
  flex-direction: column;
  gap: 3px;
}

.env-kpi-label {
  font-size: 0.72rem;
  color: var(--muted);
  font-weight: 500;
}

.env-kpi-val {
  font-family: var(--font-pixel);
  font-size: 1.75rem;
  font-weight: 400;
  letter-spacing: 0.02em;
  line-height: 1.05;
  color: var(--ink);
}

.env-kpi-val.is-warm {
  color: var(--ios-orange);
}

.env-kpi-val.is-cyan {
  color: #0ea5e9;
}

.sub-dot {
  display: inline-block;
  width: 7px;
  height: 7px;
  border-radius: 2px;
  margin-right: 5px;
  vertical-align: middle;
}
.sub-dot--lux { background: #ff9f0a; }
.sub-dot--rh { background: #0ea5e9; }

.env-kpi-sub {
  font-size: 0.69rem;
  color: var(--muted);
}

.env-layout {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 316px;
  gap: 14px;
  align-items: start;
}

.chart-card {
  display: flex;
  flex-direction: column;
  gap: 10px;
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
  gap: 11px;
  font-size: 0.76rem;
  color: var(--ink-soft);
}

.chart-toggles {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  flex-wrap: wrap;
}

.mini-toggle {
  padding: 4px 10px;
  border-radius: 999px;
  border: 1px solid var(--border-strong);
  background: var(--surface-muted);
  color: var(--muted);
  font-size: 0.72rem;
  font-weight: 600;
  cursor: pointer;
  transition: all 160ms ease;
}

.mini-toggle--on {
  background: var(--accent-soft);
  border-color: rgba(0, 122, 255, 0.35);
  color: var(--ios-blue);
}

.legend-item {
  display: inline-flex;
  align-items: center;
  gap: 5px;
}

.leg-dot {
  width: 10px;
  height: 10px;
  border-radius: 3px;
}

.leg-raw { background: rgba(120, 120, 128, 0.55); border-radius: 50%; }
.leg-kf { background: linear-gradient(135deg, #007aff, #ff9500); }
.leg-fc50 { background: rgba(0, 122, 255, 0.38); }
.leg-fc95 { background: rgba(0, 122, 255, 0.16); border: 1px dashed #0a84ff; }
.leg-miss { background: rgba(255, 59, 48, 0.35); }

.canvas-wrap {
  position: relative;
  width: 100%;
}

.canvas-wrap--temp {
  height: 298px;
}

.canvas-wrap--cusum {
  height: 112px;
}

.canvas-wrap--lux {
  height: 104px;
}

.env-canvas {
  width: 100%;
  height: 100%;
  display: block;
}

.subchart-head {
  display: flex;
  justify-content: space-between;
  font-size: 0.76rem;
  font-weight: 600;
  color: var(--ink-soft);
  padding-top: 6px;
  border-top: 1px solid var(--border);
}

.env-tooltip {
  position: absolute;
  min-width: 178px;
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

.env-sidebar {
  display: flex;
  flex-direction: column;
  gap: 14px;
}

.env-controls {
  padding: 16px;
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.ai-chat-card {
  padding: 13px;
  display: flex;
  flex-direction: column;
  gap: 9px;
}

.ai-title-wrap {
  display: inline-flex;
  align-items: center;
  gap: 7px;
}

.ai-head-logo {
  width: 20px;
  height: 20px;
  border-radius: 5px;
  object-fit: contain;
}

.ai-chat-name {
  font-size: 0.82rem;
  font-weight: 600;
  color: var(--ink);
}

.antx-bubble :deep(.ant-bubble-content) {
  font-family: var(--font-sans);
  font-size: 0.74rem;
  line-height: 1.5;
  padding: 7px 11px;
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

.ai-chat-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}

.ai-pill-status {
  padding: 2px 7px;
  border-radius: 999px;
  font-size: 0.65rem;
  font-weight: 600;
  color: var(--muted);
  background: var(--surface-muted);
  border: 1px solid var(--border);
  flex-shrink: 0;
}

.ai-pill-status.is-live {
  color: var(--success);
  background: var(--success-soft);
  border-color: rgba(52, 199, 89, 0.28);
}

.ai-chat-feed {
  display: flex;
  flex-direction: column;
  gap: 8px;
  height: 218px;
  overflow-y: auto;
  padding: 2px 2px 4px;
  scrollbar-width: thin;
}

.ai-msg {
  display: flex;
  flex-direction: column;
  max-width: 88%;
  gap: 2px;
}

.ai-msg--assistant {
  align-self: flex-start;
}

.ai-msg--user {
  align-self: flex-end;
  align-items: flex-end;
}

.ai-bubble {
  padding: 7px 11px;
  font-size: 0.75rem;
  line-height: 1.52;
  color: var(--ink);
  background: var(--surface-muted);
  border: 1px solid var(--border);
  border-radius: 14px 14px 14px 4px;
}

.ai-bubble--alert {
  border-color: rgba(255, 149, 0, 0.42);
  background: rgba(255, 149, 0, 0.08);
}

.ai-alert-tag {
  display: inline-block;
  margin-right: 5px;
  padding: 1px 6px;
  border-radius: 999px;
  font-size: 0.62rem;
  font-weight: 700;
  color: #b25000;
  background: rgba(255, 149, 0, 0.2);
  vertical-align: middle;
}

.ai-msg--user .ai-bubble {
  color: #ffffff;
  background: linear-gradient(135deg, #007aff, #0a84ff);
  border-color: transparent;
  border-radius: 14px 14px 4px 14px;
}

.ai-time {
  font-size: 0.62rem;
  color: var(--muted-light);
  padding: 0 4px;
}

.ai-typing {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 9px 12px;
}

.ai-typing span {
  width: 5px;
  height: 5px;
  border-radius: 50%;
  background: var(--muted);
  animation: ai-dot 1.1s infinite ease-in-out;
}

.ai-typing span:nth-child(2) { animation-delay: 0.16s; }
.ai-typing span:nth-child(3) { animation-delay: 0.32s; }

@keyframes ai-dot {
  0%, 80%, 100% { opacity: 0.35; transform: translateY(0); }
  40% { opacity: 1; transform: translateY(-2.5px); }
}

.ai-chips {
  display: flex;
  flex-wrap: wrap;
  gap: 5px;
}

.ai-chip {
  padding: 3px 9px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--surface);
  color: var(--ink-soft);
  font-size: 0.68rem;
  font-weight: 500;
  cursor: pointer;
  transition: border-color 150ms ease, color 150ms ease, background-color 150ms ease;
}

.ai-chip:hover:not(:disabled) {
  border-color: rgba(0, 122, 255, 0.35);
  color: var(--ios-blue);
  background: var(--accent-soft);
}

.ai-composer {
  display: flex;
  align-items: center;
  gap: 6px;
  padding: 4px 4px 4px 12px;
  border-radius: 999px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
  transition: border-color 160ms ease, box-shadow 160ms ease;
}

.ai-composer:focus-within {
  border-color: rgba(0, 122, 255, 0.45);
  box-shadow: 0 0 0 3px rgba(0, 122, 255, 0.1);
}

.ai-input {
  flex: 1;
  min-width: 0;
  border: none;
  background: transparent;
  color: var(--ink);
  font: inherit;
  font-size: 0.74rem;
  outline: none;
}

.ai-input::placeholder {
  color: var(--muted-light);
}

.ai-send-btn {
  width: 26px;
  height: 26px;
  flex-shrink: 0;
  border-radius: 50%;
  border: none;
  background: var(--ios-blue);
  color: #ffffff;
  display: grid;
  place-items: center;
  cursor: pointer;
  transition: transform 140ms ease, opacity 140ms ease;
}

.ai-send-btn:hover:not(:disabled) {
  transform: scale(1.05);
}

.ai-send-btn:disabled {
  opacity: 0.38;
  cursor: default;
}

.panel-title {
  margin: 0;
  font-size: 0.86rem;
  font-weight: 650;
  letter-spacing: -0.01em;
}

.slider-group {
  display: flex;
  flex-direction: column;
  gap: 4px;
}

.slider-label {
  display: flex;
  justify-content: space-between;
  font-size: 0.75rem;
}

.slider-hint {
  font-size: 0.68rem;
  color: var(--muted);
}

.cusum-meters {
  margin-top: 4px;
  padding-top: 10px;
  border-top: 1px solid var(--border);
}

.meter-head {
  margin: 0 0 6px;
  font-size: 0.76rem;
  font-weight: 650;
}

.meter-row {
  display: flex;
  justify-content: space-between;
  font-size: 0.72rem;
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
