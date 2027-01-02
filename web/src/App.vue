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
          <span class="brand-name">Thermo_Owl</span>
          <span class="brand-subtitle">
            环境与热场工作台
            <span
              class="hig-badge"
              :class="workbenchStore.backendOnline ? 'hig-badge--live' : 'hig-badge--sim'"
              style="margin-left: 6px"
            >
              {{ workbenchStore.backendOnline ? 'LIVE' : 'SIM' }}
            </span>
          </span>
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
          <span class="hw-pill hw-pill--ok">Hi3861</span>
          <span class="hw-pill hw-pill--ok">ESP32</span>
          <span class="hw-pill" :class="workbenchStore.backendOnline ? 'hw-pill--ok' : 'hw-pill--sim'">
            MQTT
          </span>
          <span class="hw-pill">CAL_V2</span>
        </div>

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
          title="触发全局急停并通知扫描与 ADS 抢占"
          @click="workbenchStore.triggerEmergencyStop()"
        >
          <LucideIcon name="octagon-x" :size="15" :stroke-width="2.2" />
          <span>STOP 急停</span>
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
      <span class="footer-brand">Thermo_Owl · Apple HIG / Liquid Glass 工作台</span>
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
  </div>
</template>

<script setup>
import { onMounted } from 'vue'
import { RouterLink, RouterView } from 'vue-router'
import LucideIcon from './components/LucideIcon.vue'
import { fetchHealth } from './api/telemetryClient.js'
import { workbenchStore } from './stores/workbenchStore.js'

onMounted(async () => {
  try {
    await fetchHealth({ timeoutMs: 1800 })
    workbenchStore.backendOnline = true
  } catch {
    workbenchStore.backendOnline = false
  }
})
</script>
