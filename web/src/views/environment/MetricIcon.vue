<template>
  <svg
    class="metric-icon-svg"
    viewBox="0 0 22 22"
    fill="none"
    stroke="currentColor"
    stroke-width="1.6"
    stroke-linecap="round"
    stroke-linejoin="round"
    aria-hidden="true"
    focusable="false"
  >
    <template v-if="kind === 'air_temperature'">
      <path d="M9 5.1a2 2 0 0 1 4 0v7.2a4.2 4.2 0 1 1-4 0V5.1Z" />
      <path d="M11 8.2v6" />
      <circle cx="11" cy="16.1" r="1.05" fill="currentColor" stroke="none" />
    </template>
    <template v-else-if="kind === 'humidity'">
      <path
        d="M11 3.3c2.9 3.2 5.2 6 5.2 9.2a5.2 5.2 0 0 1-10.4 0c0-3.2 2.3-6 5.2-9.2Z"
      />
      <path d="M9.5 13.9c.2 1.3 1 2.1 2.3 2.5" />
    </template>
    <template v-else-if="kind === 'illuminance'">
      <circle cx="11" cy="11" r="3.2" />
      <path
        d="M11 2.8v2.1M11 17.1v2.1M2.8 11h2.1M17.1 11h2.1M5.2 5.2l1.5 1.5M15.3 15.3l1.5 1.5M16.8 5.2l-1.5 1.5M6.7 15.3l-1.5 1.5"
      />
    </template>
  </svg>
</template>

<script setup>
defineProps({
  kind: {
    type: String,
    required: true,
  },
})
</script>

<style scoped>
.metric-icon-svg {
  display: block;
  width: 100%;
  height: 100%;
}
</style>
