<template>
  <svg
    class="metric-sparkline"
    viewBox="0 0 120 36"
    aria-hidden="true"
    focusable="false"
  >
    <path
      v-for="(line, index) in geometry.lines"
      :key="`line-${index}`"
      :d="line"
    />
    <circle
      v-for="(dot, index) in geometry.dots"
      :key="`dot-${index}`"
      :cx="dot.cx"
      :cy="dot.cy"
      r="1.8"
    />
  </svg>
</template>

<script setup>
import { computed } from 'vue'
import { buildSparklineSegments } from './environmentSparkline.js'

const WIDTH = 120
const HEIGHT = 36
const PADDING = 4

const props = defineProps({
  lineData: {
    type: Array,
    required: true,
  },
  windowStart: {
    type: Number,
    default: null,
  },
  windowEnd: {
    type: Number,
    default: null,
  },
})

const geometry = computed(() => {
  const segments = buildSparklineSegments(props.lineData)
  if (segments.length === 0) {
    return { lines: [], dots: [] }
  }

  const points = segments.flat()
  const values = points.map(([, value]) => value)
  let min = Math.min(...values)
  let max = Math.max(...values)
  if (min === max) {
    min -= 1
    max += 1
  } else {
    const padding = (max - min) * 0.15
    min -= padding
    max += padding
  }

  const start = Number.isFinite(props.windowStart)
    ? props.windowStart
    : points[0][0]
  const end = Number.isFinite(props.windowEnd)
    ? props.windowEnd
    : points[points.length - 1][0]
  const span = Math.max(1, end - start)

  const xFor = (t) => ((t - start) / span) * WIDTH
  const yFor = (value) =>
    HEIGHT -
    PADDING -
    ((value - min) / (max - min)) * (HEIGHT - PADDING * 2)

  const lines = segments
    .filter((segment) => segment.length > 1)
    .map((segment) =>
      segment
        .map(
          ([t, value], index) =>
            `${index === 0 ? 'M' : 'L'}${xFor(t).toFixed(2)} ${yFor(value).toFixed(2)}`,
        )
        .join(' '),
    )

  const dots = segments
    .filter((segment) => segment.length === 1)
    .map((segment) => ({
      cx: xFor(segment[0][0]),
      cy: yFor(segment[0][1]),
    }))

  return { lines, dots }
})
</script>

<style scoped>
.metric-sparkline {
  display: block;
  width: 100%;
  height: auto;
  overflow: visible;
}

.metric-sparkline path {
  fill: none;
  stroke: currentColor;
  stroke-width: 1.7;
  stroke-linecap: round;
  stroke-linejoin: round;
  vector-effect: non-scaling-stroke;
  opacity: 0.9;
}

.metric-sparkline circle {
  fill: currentColor;
  opacity: 0.95;
}
</style>
