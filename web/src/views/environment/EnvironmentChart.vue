<template>
  <div class="environment-chart">
    <div class="chart-stage">
      <div
        ref="chartEl"
        class="chart-canvas"
        role="img"
        :aria-label="ariaLabel"
      ></div>
      <p v-if="!hasData" class="chart-empty">当前时间窗内暂无数据</p>
    </div>
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import * as echarts from 'echarts/core'
import { LineChart, ScatterChart } from 'echarts/charts'
import {
  AxisPointerComponent,
  GridComponent,
  TooltipComponent,
} from 'echarts/components'
import { CanvasRenderer } from 'echarts/renderers'
import { ENV_KIND_META, formatMonotonic } from './environmentSeries.js'

echarts.use([
  LineChart,
  ScatterChart,
  AxisPointerComponent,
  GridComponent,
  TooltipComponent,
  CanvasRenderer,
])

function withAlpha(hexColor, alpha) {
  const value = hexColor.replace('#', '')
  const red = Number.parseInt(value.slice(0, 2), 16)
  const green = Number.parseInt(value.slice(2, 4), 16)
  const blue = Number.parseInt(value.slice(4, 6), 16)
  return `rgba(${red}, ${green}, ${blue}, ${alpha})`
}

const reduceMotion =
  typeof window !== 'undefined' &&
  typeof window.matchMedia === 'function' &&
  window.matchMedia('(prefers-reduced-motion: reduce)').matches

const props = defineProps({
  series: {
    type: Object,
    required: true,
  },
})

const chartEl = ref(null)
let chart = null
let resizeObserver = null

const hasData = computed(
  () => props.series.lineData.length > 0 || props.series.staleData.length > 0,
)

const ariaLabel = computed(() => {
  const meta = ENV_KIND_META[props.series.kind]
  return `${meta.label}随时间变化的模拟曲线，单位为${meta.unitLabel}`
})

function formatTooltip(params) {
  const items = (Array.isArray(params) ? params : [params]).filter(
    (item) =>
      Array.isArray(item.value) &&
      item.value[1] !== null &&
      item.value[1] !== undefined,
  )
  if (items.length === 0) {
    return ''
  }

  const meta = ENV_KIND_META[props.series.kind]
  const time = formatMonotonic(items[0].value[0])
  const seriesNames = {
    '过期 STALE': '过期 STALE（最近有效值）',
    孤立有效点: '孤立有效点',
  }
  const rows = items.map((item) => {
    const value = Number(item.value[1]).toFixed(meta.decimals)
    const name = seriesNames[item.seriesName] ?? meta.label
    return `${name}：${value} ${meta.unitLabel}`
  })
  return `启动后 ${time}<br/>${rows.join('<br/>')}`
}

function buildOption() {
  const {
    kind,
    lineData,
    staleData,
    validMarkerData,
    windowStart,
    windowEnd,
  } = props.series
  const meta = ENV_KIND_META[kind]
  const minimum = windowStart ?? 0
  const maximum =
    windowEnd !== null && windowEnd !== undefined && windowEnd > minimum
      ? windowEnd
      : minimum + 1000

  return {
    animation: !reduceMotion,
    animationDuration: 220,
    animationDurationUpdate: 180,
    grid: {
      left: 54,
      right: 20,
      top: 25,
      bottom: 45,
    },
    tooltip: {
      trigger: 'axis',
      axisPointer: {
        type: 'line',
        lineStyle: {
          color: 'rgba(11, 29, 51, 0.25)',
          type: 'dashed',
        },
      },
      backgroundColor: 'rgba(11, 29, 51, 0.96)',
      borderWidth: 0,
      borderRadius: 10,
      padding: [10, 12],
      textStyle: {
        color: '#ffffff',
        fontSize: 12,
      },
      formatter: formatTooltip,
    },
    xAxis: {
      type: 'value',
      min: minimum,
      max: maximum,
      name: '启动后时间',
      nameLocation: 'middle',
      nameGap: 30,
      nameTextStyle: {
        color: '#7a8490',
        fontSize: 11,
      },
      axisLine: {
        lineStyle: {
          color: '#c9bfaf',
        },
      },
      axisTick: {
        show: false,
      },
      axisLabel: {
        color: '#7a8490',
        fontFamily: '"Cascadia Mono", "Segoe UI", monospace',
        fontSize: 11,
        hideOverlap: true,
        formatter: (value) => formatMonotonic(Number(value)),
      },
      splitLine: {
        show: false,
      },
    },
    yAxis: {
      type: 'value',
      scale: true,
      name: meta.unitLabel,
      nameTextStyle: {
        color: '#7a8490',
        fontSize: 11,
      },
      axisLabel: {
        color: '#7a8490',
        fontFamily: '"Bahnschrift", "Segoe UI", sans-serif',
      },
      splitLine: {
        lineStyle: {
          color: 'rgba(15, 23, 42, 0.08)',
          type: 'dashed',
        },
      },
    },
    animation: !reduceMotion,
    animationDuration: 720,
    animationEasing: 'cubicOut',
    animationDurationUpdate: 420,
    animationEasingUpdate: 'cubicInOut',
    series: [
      {
        name: meta.label,
        type: 'line',
        data: lineData,
        connectNulls: false,
        showSymbol: false,
        smooth: 0.24,
        lineStyle: {
          color: meta.color,
          width: 2.6,
        },
        itemStyle: {
          color: meta.color,
        },
        areaStyle: {
          color: {
            type: 'linear',
            x: 0,
            y: 0,
            x2: 0,
            y2: 1,
            colorStops: [
              { offset: 0, color: withAlpha(meta.color, 0.2) },
              { offset: 1, color: withAlpha(meta.color, 0) },
            ],
          },
        },
      },
      {
        name: '过期 STALE',
        type: 'scatter',
        data: staleData,
        symbol: 'emptyCircle',
        symbolSize: 8,
        itemStyle: {
          color: meta.color,
          borderWidth: 2,
        },
        z: 3,
      },
      {
        name: '孤立有效点',
        type: 'scatter',
        data: validMarkerData,
        symbol: 'circle',
        symbolSize: 6.5,
        itemStyle: {
          color: meta.color,
        },
        z: 4,
      },
    ],
  }
}

function renderChart() {
  if (!chart) {
    return
  }
  if (!hasData.value) {
    chart.clear()
    return
  }
  chart.setOption(buildOption(), { notMerge: true })
}

function handleResize() {
  chart?.resize()
}

onMounted(() => {
  chart = echarts.init(chartEl.value)
  renderChart()

  if (typeof ResizeObserver !== 'undefined') {
    resizeObserver = new ResizeObserver(handleResize)
    resizeObserver.observe(chartEl.value)
  }
  globalThis.addEventListener('resize', handleResize)
})

watch(
  () => props.series,
  () => renderChart(),
  { flush: 'post' },
)

onBeforeUnmount(() => {
  resizeObserver?.disconnect()
  globalThis.removeEventListener('resize', handleResize)
  chart?.dispose()
  chart = null
})
</script>

<style scoped>
.environment-chart {
  min-width: 0;
}

.chart-stage {
  position: relative;
  width: 100%;
  height: 365px;
}

.chart-canvas {
  width: 100%;
  height: 100%;
}

.chart-empty {
  position: absolute;
  inset: 0;
  display: grid;
  place-items: center;
  margin: 0;
  color: var(--muted);
  font-size: 0.8rem;
  letter-spacing: 0.02em;
  pointer-events: none;
}

@media (max-width: 720px) {
  .chart-stage {
    height: 300px;
  }
}
</style>
