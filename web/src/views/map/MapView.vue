<template>
  <section class="map-page">
    <div class="hig-page-head">
      <div>
        <h1 class="hig-title">热场地图</h1>
        <p class="hig-subtitle">地面热场伪彩、等温线与云台控制（W1 壳子，W2 接标定交互画布）</p>
      </div>
      <span class="hig-badge" :class="hasLiveBackend ? 'hig-badge--live' : 'hig-badge--sim'">
        {{ hasLiveBackend ? 'LIVE API' : 'SIM 预览' }}
      </span>
    </div>

    <div class="map-grid">
      <div class="map-viewport">
        <div class="map-canvas-mock" role="img" aria-label="热场光学暗箱视口">
          <div class="map-contours"></div>
          <div class="map-hotspot tabular">
            <span class="hotspot-dot"></span>
            <span>{{ activeLayerLabel }} · {{ hasLiveBackend ? '等待实测帧' : 'SIM 待接入' }}</span>
          </div>
        </div>

        <!-- Floating .glass3d Liquid Glass layer & STOP toolbar -->
        <div class="map-toolbar glass3d">
          <button
            v-for="item in layers"
            :key="item.id"
            type="button"
            class="glass-pill-btn"
            :class="{ 'is-active': activeLayer === item.id }"
            @click="activeLayer = item.id"
          >
            {{ item.label }}
          </button>
          <span class="toolbar-sep" aria-hidden="true"></span>
          <button type="button" class="glass-pill-btn glass-stop-btn" @click="notice = '已发出急停指令（W2 接真实串口/MQTT）'">
            <LucideIcon name="octagon-x" :size="15" :stroke-width="2.3" />
            <span>STOP</span>
          </button>
        </div>
      </div>

      <aside class="map-side">
        <div class="hig-list">
          <div class="hig-list-row">
            <span class="hig-icon-badge hig-icon-badge--blue"><LucideIcon name="wifi" :size="17" /></span>
            <div class="row-copy">
              <strong>后端通信</strong>
              <span>{{ hasLiveBackend ? 'FastAPI 在线' : '未连接，回退预览' }}</span>
            </div>
          </div>
          <div class="hig-list-row">
            <span class="hig-icon-badge hig-icon-badge--orange"><LucideIcon name="thermometer" :size="17" /></span>
            <div class="row-copy">
              <strong>红外点测</strong>
              <span class="tabular">{{ gimbalText }}</span>
            </div>
          </div>
          <div class="hig-list-row">
            <span class="hig-icon-badge hig-icon-badge--green"><LucideIcon name="crosshair" :size="17" /></span>
            <div class="row-copy">
              <strong>标定状态</strong>
              <span>{{ thermalText }}</span>
            </div>
          </div>
        </div>

        <div class="hig-card map-actions">
          <div class="metric-grid tabular">
            <div><small>MAX</small><strong>--.-°C</strong></div>
            <div><small>MIN</small><strong>--.-°C</strong></div>
            <div><small>AIR</small><strong>--.-°C</strong></div>
            <div><small>COV</small><strong>--%</strong></div>
          </div>
          <div class="action-row">
            <button type="button" class="hig-btn" @click="notice = '回中指令将在 W2 接入云台控制接口'">
              <LucideIcon name="home" :size="16" />
              <span>回中</span>
            </button>
            <button type="button" class="hig-btn hig-btn--primary" @click="notice = '未标定时后端将拒绝实扫'">
              <LucideIcon name="play" :size="16" />
              <span>开始扫描</span>
            </button>
            <button type="button" class="hig-btn hig-btn--danger" @click="notice = '急停优先于一切扫描与显示任务'">
              <LucideIcon name="octagon-x" :size="16" />
              <span>急停</span>
            </button>
          </div>
          <p v-if="notice" class="map-notice">{{ notice }}</p>
        </div>
      </aside>
    </div>
  </section>
</template>

<script setup>
import { computed, onMounted, ref } from 'vue'
import LucideIcon from '../../components/LucideIcon.vue'
import { fetchGimbalStatus, fetchThermalState } from '../../api/telemetryClient.js'

const layers = [
  { id: 'heat', label: '热力' },
  { id: 'lines', label: '等温线' },
  { id: 'diff', label: '温差' },
  { id: 'conf', label: '置信度' },
  { id: 'risk', label: '风险' },
]

const activeLayer = ref('heat')
const hasLiveBackend = ref(false)
const gimbalText = ref('等待连接云台状态')
const thermalText = ref('未标定 · 禁止实扫')
const notice = ref('')

const activeLayerLabel = computed(
  () => layers.find((l) => l.id === activeLayer.value)?.label ?? '热力',
)

onMounted(async () => {
  try {
    const [g, t] = await Promise.all([
      fetchGimbalStatus({ timeoutMs: 1800 }),
      fetchThermalState({ timeoutMs: 1800 }),
    ])
    hasLiveBackend.value = true
    gimbalText.value = g?.connected ? `云台已连接 · ${g.port ?? ''}` : '云台未连接'
    thermalText.value = t?.running ? '扫描进行中' : '待机（需先确认标定）'
  } catch {
    hasLiveBackend.value = false
  }
})
</script>

<style scoped>
.map-grid {
  display: grid;
  grid-template-columns: minmax(0, 1.8fr) minmax(280px, 1fr);
  gap: 20px;
}

.map-viewport {
  position: relative;
  border-radius: 24px;
  overflow: hidden;
  min-height: 440px;
  background: radial-gradient(circle at 60% 42%, #d95d22 0%, #3b1d5a 38%, #0c1622 76%);
  border: 1px solid rgba(255, 255, 255, 0.14);
  box-shadow: var(--shadow);
  display: grid;
  place-items: center;
}

.map-canvas-mock {
  position: relative;
  width: 100%;
  height: 100%;
  display: grid;
  place-items: center;
}

.map-contours {
  position: absolute;
  inset: 0;
  background-image:
    repeating-radial-gradient(circle at 60% 42%, transparent 0 38px, rgba(255, 255, 255, 0.18) 38px 39px);
  opacity: 0.6;
}

.map-hotspot {
  position: relative;
  display: inline-flex;
  align-items: center;
  gap: 8px;
  padding: 8px 14px;
  border-radius: 999px;
  color: #f8fafc;
  background: rgba(12, 22, 34, 0.56);
  border: 1px solid rgba(255, 255, 255, 0.22);
  font-size: 0.85rem;
  font-weight: 600;
}

.hotspot-dot {
  width: 9px;
  height: 9px;
  border-radius: 50%;
  background: #ff9500;
  box-shadow: 0 0 0 5px rgba(255, 149, 0, 0.28);
}

.map-toolbar {
  position: absolute;
  left: 50%;
  bottom: 18px;
  transform: translateX(-50%);
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 6px;
  border-radius: 999px;
  max-width: calc(100% - 24px);
}

.glass-pill-btn {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  border: 0;
  background: transparent;
  color: rgba(248, 250, 252, 0.88);
  font-size: 0.8rem;
  font-weight: 600;
  padding: 7px 12px;
  border-radius: 999px;
  cursor: pointer;
  white-space: nowrap;
  transition: background-color 200ms ease, color 200ms ease, transform 150ms ease;
}

.glass-pill-btn:hover {
  background: rgba(255, 255, 255, 0.14);
}

.glass-pill-btn.is-active {
  background: rgba(255, 255, 255, 0.92);
  color: #0c1622;
}

.glass-stop-btn {
  background: #ff3b30;
  color: #ffffff;
}

.toolbar-sep {
  width: 1px;
  height: 20px;
  background: rgba(255, 255, 255, 0.22);
  margin: 0 3px;
}

.map-side {
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.row-copy {
  display: flex;
  flex-direction: column;
  font-size: 0.86rem;
}

.row-copy span {
  color: var(--muted);
  font-size: 0.8rem;
}

.metric-grid {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 12px;
  margin-bottom: 16px;
}

.metric-grid small {
  display: block;
  color: var(--muted);
  font-size: 0.72rem;
  font-weight: 600;
}

.metric-grid strong {
  font-size: 1.2rem;
  font-family: var(--font-mono);
}

.action-row {
  display: flex;
  flex-wrap: wrap;
  gap: 8px;
}

.map-notice {
  margin: 12px 0 0;
  color: var(--muted);
  font-size: 0.78rem;
}

@media (max-width: 960px) {
  .map-grid {
    grid-template-columns: 1fr;
  }
}
</style>
