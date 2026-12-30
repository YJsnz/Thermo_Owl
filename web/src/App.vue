<template>
  <div class="app-shell">
    <header class="app-header">
      <RouterLink
        class="brand"
        to="/environment"
        aria-label="Thermo_Owl 环境曲线"
      >
        <img
          class="brand-logo"
          src="/branding/product-symbol.png"
          alt="Thermo_Owl 产品标识"
        />
        <span class="brand-copy">
          <span class="brand-name">Thermo_Owl</span>
          <span class="brand-subtitle">环境与热场工作台</span>
        </span>
      </RouterLink>
      <nav class="app-nav" aria-label="工作台导航">
        <RouterLink class="nav-link" to="/environment">环境曲线</RouterLink>
      </nav>
    </header>

    <main class="app-main">
      <RouterView />
    </main>

    <footer class="app-footer">
      <span>Thermo_Owl · 环境监测工作台</span>
      <span>当前页面使用本地模拟环境消息</span>
    </footer>
  </div>
</template>

<script setup>
import { RouterLink, RouterView } from 'vue-router'
</script>
