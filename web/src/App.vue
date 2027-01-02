<template>
  <div class="ambient-bg" aria-hidden="true">
    <div class="ambient-blob ambient-blob--a"></div>
    <div class="ambient-blob ambient-blob--b"></div>
    <div class="ambient-blob ambient-blob--c"></div>
  </div>

  <div class="app-shell">
    <header class="app-header">
      <RouterLink class="brand" to="/environment" aria-label="Thermo_Owl 工作台首页">
        <span class="brand-mark">
          <img
            class="brand-logo"
            src="/branding/product-symbol.png"
            alt="Thermo_Owl 产品标识"
          />
        </span>
        <span class="brand-copy">
          <span class="brand-name">OwlLAB</span>
        </span>
      </RouterLink>

      <nav class="app-nav glass3d glass3d--light" aria-label="工作台导航">
        <RouterLink class="nav-link" to="/environment">
          <LucideIcon name="activity" :size="16" :stroke-width="2.1" />
          <span>环境监测</span>
        </RouterLink>
        <RouterLink class="nav-link" to="/diagnostics">
          <LucideIcon name="cpu" :size="16" :stroke-width="2.1" />
          <span>ADS 诊断</span>
        </RouterLink>
        <RouterLink class="nav-link" to="/map">
          <LucideIcon name="flame" :size="16" :stroke-width="2.1" />
          <span>热场地图</span>
        </RouterLink>
        <RouterLink class="nav-link" to="/assistant">
          <LucideIcon name="sparkles" :size="16" :stroke-width="2.1" />
          <span>AI 助手</span>
        </RouterLink>
      </nav>

      <div class="header-right">
        <div class="hw-pills" aria-label="链路状态">
          <span
            class="hw-pill"
            :class="workbenchStore.backendOnline && workbenchStore.hi3861Online === true ? 'hw-pill--ok' : 'hw-pill--sim'"
          >
            Hi3861
          </span>
          <span
            class="hw-pill"
            :class="workbenchStore.backendOnline && workbenchStore.esp32Online === true ? 'hw-pill--ok' : 'hw-pill--sim'"
          >
            ESP32
          </span>
          <span class="hw-pill" :class="workbenchStore.backendOnline && workbenchStore.mqttConnected ? 'hw-pill--ok' : 'hw-pill--sim'">
            MQTT
          </span>
          <span class="hw-pill hw-pill--sim">SIM</span>
        </div>

        <button
          type="button"
          class="icon-btn"
          style="position: relative"
          title="异常通知中心"
          aria-label="异常通知中心"
          @click="notifOpen = true"
        >
          <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
            <path d="M6 8a6 6 0 0 1 12 0c0 7 3 9 3 9H3s3-2 3-9" />
            <path d="M10.3 21a1.94 1.94 0 0 0 3.4 0" />
          </svg>
          <span v-if="unreadCount > 0" class="bell-badge">{{ unreadCount > 9 ? '9+' : unreadCount }}</span>
        </button>

        <button
          type="button"
          class="icon-btn"
          title="系统设置与 DeepSeek API"
          aria-label="系统设置"
          @click="settingsOpen = true"
        >
          <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
            <circle cx="12" cy="12" r="3" />
            <path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 0 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 0 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 0 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 0 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 0 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 0 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 0 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 0 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z" />
          </svg>
        </button>

        <button
          type="button"
          class="icon-btn"
          :title="workbenchStore.theme === 'dark' ? '切换浅色模式' : '切换深色模式'"
          :aria-label="workbenchStore.theme === 'dark' ? '切换浅色模式' : '切换深色模式'"
          @click="workbenchStore.toggleTheme()"
        >
          <svg v-if="workbenchStore.theme === 'dark'" width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
            <circle cx="12" cy="12" r="4" />
            <path d="M12 2v2M12 20v2M4.93 4.93l1.41 1.41M17.66 17.66l1.41 1.41M2 12h2M20 12h2M6.34 17.66l-1.41 1.41M19.07 4.93l-1.41 1.41" />
          </svg>
          <svg v-else width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
            <path d="M12 3a6 6 0 0 0 9 9 9 9 0 1 1-9-9Z" />
          </svg>
        </button>

        <button
          type="button"
          class="stop-btn"
          :title="workbenchStore.backendOnline ? '向后端下发 /api/v1/gimbal/stop 急停并停止本地模拟' : '离线演示模式：仅停止本地模拟，未发送真实硬件急停'"
          @click="workbenchStore.triggerEmergencyStop()"
        >
          <LucideIcon name="octagon-x" :size="15" :stroke-width="2.2" />
          <span>{{ workbenchStore.backendOnline ? 'STOP 急停' : 'STOP (SIM)' }}</span>
        </button>
      </div>
    </header>

    <main class="app-main">
      <RouterView v-slot="{ Component }">
        <Transition name="hig-page" mode="out-in">
          <component :is="Component" />
        </Transition>
      </RouterView>
    </main>

    <footer class="app-footer">
      <span class="footer-brand">OwlLAB · Apple HIG / Liquid Glass 工作台</span>
      <span class="footer-note">
        <span
          class="footer-dot"
          :style="{ background: workbenchStore.backendOnline ? 'var(--ios-green)' : 'var(--ios-orange)' }"
          aria-hidden="true"
        ></span>
        {{ workbenchStore.backendOnline ? '局域网 FastAPI 已连接' : '当前使用本地模拟数据回退（未连接 FastAPI）' }}
      </span>
    </footer>

    <Transition name="toast-fade">
      <div v-if="workbenchStore.toastVisible" class="toast-glass glass3d" role="status" aria-live="polite">
        <LucideIcon name="shield-check" :size="16" :stroke-width="2.1" />
        <span>{{ workbenchStore.toastMsg }}</span>
      </div>
    </Transition>

    <RouterLink
      v-if="route.path !== '/assistant'"
      to="/assistant"
      class="mascot-fab glass3d"
      :title="`${workbenchStore.mascotCaption} · 点击打开 OwlBot`"
      aria-label="打开 OwlBot 智能体助手"
    >
      <OwlMascot :size="46" />
      <span class="fab-caption">{{ workbenchStore.mascotCaption }}</span>
    </RouterLink>

    <GlobalDrawers v-model:notif-open="notifOpen" v-model:settings-open="settingsOpen" />
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import { RouterLink, RouterView, useRoute } from 'vue-router'
import LucideIcon from './components/LucideIcon.vue'
import OwlMascot from './components/OwlMascot.vue'
import GlobalDrawers from './components/GlobalDrawers.vue'
import { fetchDevices, fetchHealth } from './api/telemetryClient.js'
import { workbenchStore } from './stores/workbenchStore.js'

const route = useRoute()
const notifOpen = ref(false)
const settingsOpen = ref(false)
const unreadCount = computed(
  () => workbenchStore.notifications.filter((n) => !n.read).length,
)

let probeTimer = null

async function probeBackendStatus() {
  try {
    const h = await fetchHealth({ timeoutMs: 1800 })
    const ok = Boolean(h?.ok)
    workbenchStore.backendOnline = ok
    workbenchStore.mqttConnected = Boolean(ok && h?.mqtt_connected)
    workbenchStore.lastProbeAt = new Date().toLocaleTimeString()
    if (ok) {
      workbenchStore.startLiveTelemetry()
      try {
        const d = await fetchDevices({ timeoutMs: 1800 })
        workbenchStore.applyDevicesSnapshot(d?.items)
      } catch {
        workbenchStore.hi3861Online = null
        workbenchStore.esp32Online = null
      }
    } else {
      workbenchStore.stopLiveTelemetry()
      workbenchStore.hi3861Online = null
      workbenchStore.esp32Online = null
    }
  } catch {
    workbenchStore.backendOnline = false
    workbenchStore.mqttConnected = false
    workbenchStore.hi3861Online = null
    workbenchStore.esp32Online = null
    workbenchStore.stopLiveTelemetry()
  }
}

onMounted(() => {
  probeBackendStatus()
  probeTimer = setInterval(probeBackendStatus, 30000)
})

onBeforeUnmount(() => {
  if (probeTimer) {
    clearInterval(probeTimer)
    probeTimer = null
  }
  workbenchStore.stopLiveTelemetry()
})
</script>

<style scoped>
.bell-badge {
  position: absolute;
  top: -2px;
  right: -2px;
  min-width: 15px;
  height: 15px;
  padding: 0 4px;
  border-radius: 999px;
  background: var(--ios-red);
  color: #ffffff;
  font-size: 0.6rem;
  font-weight: 700;
  display: grid;
  place-items: center;
  line-height: 1;
}

.mascot-fab {
  position: fixed;
  right: 22px;
  bottom: 22px;
  z-index: 45;
  display: inline-flex;
  align-items: center;
  gap: 8px;
  padding: 5px 12px 5px 6px;
  border-radius: 999px;
  color: #f5f5f7;
  text-decoration: none;
  transition: transform 180ms ease;
}

.mascot-fab:hover {
  transform: translateY(-2px) scale(1.03);
}

.fab-caption {
  font-size: 0.72rem;
  font-weight: 600;
  white-space: nowrap;
}
</style>
