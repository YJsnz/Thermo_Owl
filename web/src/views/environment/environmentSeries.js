export const FLAG_INVALID = 1
export const FLAG_STALE = 2

export const ENV_KIND_ORDER = ['air_temperature', 'humidity', 'illuminance']

export const ENV_KIND_META = {
  air_temperature: {
    label: '空气温度',
    unitLabel: '°C',
    decimals: 2,
    color: '#dc6331',
    softColor: '#fbe7dc',
    toDisplay: (rawValue) => rawValue / 100,
  },
  humidity: {
    label: '相对湿度',
    unitLabel: '%RH',
    decimals: 0,
    color: '#168a86',
    softColor: '#dff2f0',
    toDisplay: (rawValue) => rawValue,
  },
  illuminance: {
    label: '照度',
    unitLabel: 'lx',
    decimals: 0,
    color: '#b57b1d',
    softColor: '#f8efda',
    toDisplay: (rawValue) => rawValue,
  },
}

export function compareSamples(a, b) {
  return a.t_mono_ms - b.t_mono_ms || a.seq - b.seq
}

export function isInvalidFlags(flags) {
  return (flags & FLAG_INVALID) !== 0
}

export function isStaleFlags(flags) {
  return !isInvalidFlags(flags) && (flags & FLAG_STALE) !== 0
}

export function toDisplayValue(kind, rawValue) {
  const meta = ENV_KIND_META[kind]
  if (!meta) {
    throw new Error(`Unknown environment kind: ${kind}`)
  }
  return meta.toDisplay(rawValue)
}

export function formatReading(kind, rawValue) {
  const meta = ENV_KIND_META[kind]
  return toDisplayValue(kind, rawValue).toFixed(meta.decimals)
}

export function formatMonotonic(ms) {
  if (!Number.isFinite(ms) || ms < 0) {
    return '—'
  }
  const totalSeconds = Math.floor(ms / 1000)
  const hours = Math.floor(totalSeconds / 3600)
  const minutes = Math.floor((totalSeconds % 3600) / 60)
  const seconds = totalSeconds % 60
  if (hours > 0) {
    return `${hours}:${String(minutes).padStart(2, '0')}:${String(seconds).padStart(2, '0')}`
  }
  return `${minutes}:${String(seconds).padStart(2, '0')}`
}

export function latestSample(messages, kind) {
  let latest = null
  for (const sample of messages) {
    if (sample.kind !== kind) {
      continue
    }
    if (
      latest === null ||
      sample.t_mono_ms > latest.t_mono_ms ||
      (sample.t_mono_ms === latest.t_mono_ms && sample.seq > latest.seq)
    ) {
      latest = sample
    }
  }
  return latest
}

export function summarizeLatestByKind(messages) {
  return Object.fromEntries(
    ENV_KIND_ORDER.map((kind) => {
      const latest = latestSample(messages, kind)
      if (!latest) {
        return [
          kind,
          { kind, state: 'empty', rawValue: null, t_mono_ms: null, flags: null },
        ]
      }
      if (isInvalidFlags(latest.flags)) {
        return [
          kind,
          {
            kind,
            state: 'invalid',
            rawValue: null,
            t_mono_ms: latest.t_mono_ms,
            flags: latest.flags,
          },
        ]
      }
      return [
        kind,
        {
          kind,
          state: isStaleFlags(latest.flags) ? 'stale' : 'valid',
          rawValue: latest.value,
          t_mono_ms: latest.t_mono_ms,
          flags: latest.flags,
        },
      ]
    }),
  )
}

export function buildEnvironmentSeries(messages, kind, windowMs) {
  const samples = messages
    .filter((sample) => sample.kind === kind)
    .sort(compareSamples)
  if (samples.length === 0) {
    return {
      kind,
      lineData: [],
      staleData: [],
      validMarkerData: [],
      windowStart: null,
      windowEnd: null,
      latest: null,
    }
  }

  const windowEnd = samples[samples.length - 1].t_mono_ms
  const windowStart = Math.max(0, windowEnd - windowMs)
  const lineData = []
  const staleData = []

  for (const sample of samples) {
    if (sample.t_mono_ms < windowStart || sample.t_mono_ms > windowEnd) {
      continue
    }
    if (isInvalidFlags(sample.flags)) {
      lineData.push([sample.t_mono_ms, null])
    } else if (isStaleFlags(sample.flags)) {
      lineData.push([sample.t_mono_ms, null])
      staleData.push([sample.t_mono_ms, toDisplayValue(kind, sample.value)])
    } else {
      lineData.push([sample.t_mono_ms, toDisplayValue(kind, sample.value)])
    }
  }

  // 两侧都是缺测（或位于窗口边界）的有效点不会被折线连接，需要单独标记。
  const validMarkerData = []
  for (let i = 0; i < lineData.length; i += 1) {
    if (lineData[i][1] === null) {
      continue
    }
    const previousIsMissing =
      i === 0 || lineData[i - 1][1] === null
    const nextIsMissing =
      i === lineData.length - 1 || lineData[i + 1][1] === null
    if (previousIsMissing && nextIsMissing) {
      validMarkerData.push(lineData[i])
    }
  }

  return {
    kind,
    lineData,
    staleData,
    validMarkerData,
    windowStart,
    windowEnd,
    latest: samples[samples.length - 1],
  }
}

export function collectQualityEvents(messages, limit = 6) {
  return messages
    .filter((sample) => (sample.flags & (FLAG_INVALID | FLAG_STALE)) !== 0)
    .sort(compareSamples)
    .reverse()
    .slice(0, limit)
    .map((sample) => {
      const invalid = isInvalidFlags(sample.flags)
      return {
        key: `${sample.boot_id}-${sample.seq}`,
        kind: sample.kind,
        seq: sample.seq,
        t_mono_ms: sample.t_mono_ms,
        flags: sample.flags,
        status: invalid ? 'invalid' : 'stale',
        statusLabel: invalid ? '缺测' : '过期',
      }
    })
}
