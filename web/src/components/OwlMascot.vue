<template>
  <span
    class="owl-mascot"
    :class="[animate ? `is-${effectiveState}` : '']"
    :style="{ width: `${size}px`, height: `${size}px` }"
  >
    <img
      :src="src"
      :alt="`OwlBot ${effectiveState}`"
      class="owl-mascot-img"
      draggable="false"
    />
  </span>
</template>

<script setup>
import { computed } from 'vue'
import { workbenchStore } from '../stores/workbenchStore.js'

const props = defineProps({
  state: { type: String, default: '' },
  size: { type: [Number, String], default: 48 },
  animate: { type: Boolean, default: true },
})

const map = {
  idle: '/mascot/owl-idle.png',
  thinking: '/mascot/owl-thinking.png',
  scanning: '/mascot/owl-scanning.png',
  alert: '/mascot/owl-alert.png',
  success: '/mascot/owl-success.png',
}

const effectiveState = computed(() => props.state || workbenchStore.mascotState || 'idle')
const src = computed(() => map[effectiveState.value] || map.idle)
</script>

<style scoped>
.owl-mascot {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  flex-shrink: 0;
  user-select: none;
}

.owl-mascot-img {
  width: 100%;
  height: 100%;
  object-fit: contain;
  image-rendering: pixelated;
}

.is-idle {
  animation: owl-float 3.2s ease-in-out infinite;
}

.is-thinking {
  animation: owl-tilt 2s ease-in-out infinite;
}

.is-scanning {
  animation: owl-scan 1.4s ease-in-out infinite;
}

.is-alert {
  animation: owl-shake 0.5s ease-in-out infinite;
}

.is-success {
  animation: owl-bounce 0.8s ease-in-out infinite;
}

@keyframes owl-float {
  0%, 100% { transform: translateY(0); }
  50% { transform: translateY(-2.5px); }
}

@keyframes owl-tilt {
  0%, 100% { transform: rotate(-3deg); }
  50% { transform: rotate(3deg); }
}

@keyframes owl-scan {
  0%, 100% { transform: scale(1); }
  50% { transform: scale(1.06); }
}

@keyframes owl-shake {
  0%, 100% { transform: translateX(0); }
  25% { transform: translateX(-2px); }
  75% { transform: translateX(2px); }
}

@keyframes owl-bounce {
  0%, 100% { transform: translateY(0) scale(1); }
  50% { transform: translateY(-4px) scale(1.04); }
}

@media (prefers-reduced-motion: reduce) {
  .owl-mascot {
    animation: none !important;
  }
}
</style>
