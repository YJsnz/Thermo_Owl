<template>
  <section class="assistant-page">
    <div class="hig-page-head">
      <div>
        <h1 class="hig-title">AI 助手</h1>
        <p class="hig-subtitle">受控分析与复测确认工作流（P2 阶段，将在 W4 接入服务端）</p>
      </div>
      <span class="hig-badge hig-badge--sim">LOCAL FALLBACK</span>
    </div>

    <div class="hig-list">
      <div class="hig-list-row">
        <span class="hig-icon-badge hig-icon-badge--purple"><LucideIcon name="sparkles" :size="17" /></span>
        <div class="row-copy">
          <strong>证据驱动问答</strong>
          <span>回答必须附带数据库证据编号、时间窗与反例</span>
        </div>
      </div>
      <div class="hig-list-row">
        <span class="hig-icon-badge hig-icon-badge--green"><LucideIcon name="shield-check" :size="17" /></span>
        <div class="row-copy">
          <strong>人工确认门禁</strong>
          <span>任何局部复测计划必须经用户点击确认并通过服务端/板端边界校验</span>
        </div>
      </div>
      <div class="hig-list-row">
        <span class="hig-icon-badge hig-icon-badge--orange"><LucideIcon name="database" :size="17" /></span>
        <div class="row-copy">
          <strong>本地统计回退</strong>
          <span>模型不可用或断网时，环境监测与热场查询保持完全正常</span>
        </div>
      </div>
    </div>
  </section>
</template>

<script setup>
import LucideIcon from '../../components/LucideIcon.vue'
</script>

<style scoped>
.row-copy {
  display: flex;
  flex-direction: column;
  font-size: 0.9rem;
}

.row-copy span {
  font-size: 0.8rem;
  color: var(--muted);
}
</style>
