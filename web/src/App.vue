<template>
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
          <span class="brand-subtitle">环境与热场工作台</span>
        </span>
      </RouterLink>

      <nav class="app-nav glass3d glass3d--light" aria-label="工作台导航">
        <RouterLink class="nav-link" to="/environment">
          <LucideIcon name="activity" :size="16" :stroke-width="2.1" />
          <span>环境曲线</span>
        </RouterLink>
        <RouterLink class="nav-link" to="/map">
          <LucideIcon name="flame" :size="16" :stroke-width="2.1" />
          <span>热场地图</span>
        </RouterLink>
        <RouterLink class="nav-link" to="/diagnostics">
          <LucideIcon name="cpu" :size="16" :stroke-width="2.1" />
          <span>诊断与实验</span>
        </RouterLink>
        <RouterLink class="nav-link" to="/assistant">
          <LucideIcon name="sparkles" :size="16" :stroke-width="2.1" />
          <span>AI 助手</span>
        </RouterLink>
      </nav>

      <span class="status-pill" :title="backendOnline ? '已连接 FastAPI 后端' : '后端离线，使用本地模拟/回退'">
        <span class="status-dot" :class="{ 'status-dot--live': backendOnline }" aria-hidden="true"></span>
        <span>{{ backendOnline ? '在线' : 'SIM 回退' }}</span>
      </span>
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
        <span class="footer-dot" :style="{ background: backendOnline ? 'var(--ios-green)' : 'var(--ios-orange)' }" aria-hidden="true"></span>
        {{ backendOnline ? '局域网 FastAPI 已连接' : '当前使用本地模拟数据回退（未连接 FastAPI）' }}
      </span>
    </footer>
  </div>
</template>

<script setup>
import { onMounted, ref } from 'vue'
import { RouterLink, RouterView } from 'vue-router'
import LucideIcon from './components/LucideIcon.vue'
import { fetchHealth } from './api/telemetryClient.js'

const backendOnline = ref(false)

onMounted(async () => {
  try {
    await fetchHealth({ timeoutMs: 1800 })
    backendOnline.value = true
  } catch {
    backendOnline.value = false
  }
})
</script>
