<template>
  <section class="diag-page">
    <div class="hig-page-head">
      <div>
        <h1 class="hig-title">诊断与实验</h1>
        <p class="hig-subtitle">设备健康状态、命令回执与 ADS v2 调度对比基线</p>
      </div>
      <span class="hig-badge" :class="online ? 'hig-badge--live' : 'hig-badge--sim'">
        {{ online ? 'LIVE API' : '离线基线' }}
      </span>
    </div>

    <div class="diag-grid">
      <div class="hig-list">
        <div class="hig-list-row">
          <span class="hig-icon-badge hig-icon-badge--green"><LucideIcon name="heart-pulse" :size="17" /></span>
          <div class="row-copy">
            <strong>服务端健康</strong>
            <span>{{ healthText }}</span>
          </div>
        </div>
        <div class="hig-list-row">
          <span class="hig-icon-badge hig-icon-badge--blue"><LucideIcon name="cpu" :size="17" /></span>
          <div class="row-copy">
            <strong>在线设备</strong>
            <span class="tabular">{{ deviceCount }} 台</span>
          </div>
        </div>
        <div class="hig-list-row">
          <span class="hig-icon-badge hig-icon-badge--purple"><LucideIcon name="flask-conical" :size="17" /></span>
          <div class="row-copy">
            <strong>实验归档</strong>
            <span class="tabular">{{ expCount }} 组</span>
          </div>
        </div>
      </div>

      <div class="hig-card">
        <h2 class="card-title">S3 重载仿真基线（60s，U = 1.34）</h2>
        <div class="bench-table-wrap">
          <table class="bench-table tabular">
            <thead>
              <tr>
                <th>策略</th>
                <th>完成/释放</th>
                <th>HIGH 违约</th>
                <th>MID P95</th>
                <th>LOW 完成</th>
                <th>未交付率</th>
              </tr>
            </thead>
            <tbody>
              <tr><td>FP</td><td>3926 / 4320</td><td>0</td><td>145 ms</td><td>206</td><td>9.12%</td></tr>
              <tr><td>EDF</td><td>3935 / 4320</td><td>0</td><td>463 ms</td><td>215</td><td>8.91%</td></tr>
              <tr><td>ADS (legacy)</td><td>3721 / 3900</td><td>0</td><td>145 ms</td><td>1</td><td>13.87%</td></tr>
              <tr class="is-highlight"><td><strong>ADS v2</strong></td><td><strong>3987 / 3990</strong></td><td><strong>0</strong></td><td><strong>149 ms</strong></td><td><strong>267</strong></td><td><strong>7.71%</strong></td></tr>
            </tbody>
          </table>
        </div>
      </div>
    </div>
  </section>
</template>

<script setup>
import { onMounted, ref } from 'vue'
import LucideIcon from '../../components/LucideIcon.vue'
import { fetchDevices, fetchExperiments, fetchHealth } from '../../api/telemetryClient.js'

const online = ref(false)
const healthText = ref('未连接 FastAPI（展示本地静态基线）')
const deviceCount = ref(0)
const expCount = ref(0)

onMounted(async () => {
  try {
    const [h, d, e] = await Promise.all([
      fetchHealth({ timeoutMs: 1800 }),
      fetchDevices({ timeoutMs: 1800 }),
      fetchExperiments({ timeoutMs: 1800 }),
    ])
    online.value = true
    healthText.value = h?.status === 'ok' ? '运行正常' : JSON.stringify(h)
    deviceCount.value = Array.isArray(d?.items) ? d.items.length : Array.isArray(d) ? d.length : 0
    expCount.value = Array.isArray(e?.items) ? e.items.length : Array.isArray(e) ? e.length : 0
  } catch {
    online.value = false
  }
})
</script>

<style scoped>
.diag-grid {
  display: grid;
  grid-template-columns: minmax(260px, 0.9fr) minmax(0, 1.6fr);
  gap: 20px;
}

.row-copy {
  display: flex;
  flex-direction: column;
  font-size: 0.88rem;
}

.row-copy span {
  font-size: 0.8rem;
  color: var(--muted);
}

.card-title {
  margin: 0 0 14px;
  font-size: 1rem;
  font-weight: 700;
}

.bench-table-wrap {
  overflow-x: auto;
}

.bench-table {
  width: 100%;
  border-collapse: collapse;
  font-size: 0.84rem;
}

.bench-table th,
.bench-table td {
  padding: 10px 12px;
  text-align: left;
  border-bottom: 1px solid var(--border);
}

.bench-table th {
  color: var(--muted);
  font-weight: 600;
}

.bench-table tr.is-highlight {
  background: rgba(0, 122, 255, 0.08);
  color: #0050b3;
}

@media (max-width: 900px) {
  .diag-grid {
    grid-template-columns: 1fr;
  }
}
</style>
