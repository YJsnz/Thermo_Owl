export const MOCK_DEVICE = 'bearpi-sim-01'
export const MOCK_BOOT_ID = 'sim-boot-01'
export const MOCK_TICK_MS = 1000
export const DEFAULT_PREFILL_MS = 15 * 60 * 1000

const KIND_CONFIG = {
  air_temperature: {
    intervalMs: 3000,
    unit: 'centi_celsius',
    invalidMod: 13,
    invalidRem: 5,
    staleMod: 31,
    staleRem: 17,
    rawValueAt: (t) =>
      Math.round(
        2400 + 180 * Math.sin(t / 120000) + 40 * Math.sin(t / 28000),
      ),
  },
  humidity: {
    intervalMs: 3000,
    unit: 'percent_rh',
    invalidMod: 13,
    invalidRem: 5,
    staleMod: 31,
    staleRem: 17,
    rawValueAt: (t) => Math.round(52 + 4 * Math.sin(t / 90000 + 0.7)),
  },
  illuminance: {
    intervalMs: 1000,
    unit: 'lux',
    invalidMod: 17,
    invalidRem: 7,
    staleMod: 37,
    staleRem: 19,
    rawValueAt: (t) => Math.round(320 + 80 * Math.sin(t / 45000 + 0.3)),
  },
}

function sampleState(kind, t) {
  const config = KIND_CONFIG[kind]
  const index = t / config.intervalMs
  if (index % config.invalidMod === config.invalidRem) {
    return 'invalid'
  }
  if (index % config.staleMod === config.staleRem) {
    return 'stale'
  }
  return 'valid'
}

function lastValidValue(kind, t) {
  const config = KIND_CONFIG[kind]
  let previous = t - config.intervalMs
  while (previous >= 0) {
    if (sampleState(kind, previous) === 'valid') {
      return config.rawValueAt(previous)
    }
    previous -= config.intervalMs
  }
  return config.rawValueAt(0)
}

function makeMessage(kind, t, seq, device, bootId) {
  const config = KIND_CONFIG[kind]
  const state = sampleState(kind, t)
  const value =
    state === 'invalid'
      ? 0
      : state === 'stale'
        ? lastValidValue(kind, t)
        : config.rawValueAt(t)
  const flags = state === 'invalid' ? 1 : state === 'stale' ? 2 : 0

  return {
    schema: 'ts/v1/env',
    device,
    boot_id: bootId,
    seq,
    t_mono_ms: t,
    kind,
    value,
    unit: config.unit,
    flags,
  }
}

/**
 * 生成一段确定性模拟 env 样本。
 * sinceMs 是开区间下界（不含），toMs 是闭区间上界。
 */
export function generateMockEnvMessages({
  sinceMs = -1,
  toMs,
  nextSeq = 0,
  device = MOCK_DEVICE,
  bootId = MOCK_BOOT_ID,
} = {}) {
  if (!Number.isFinite(sinceMs) || !Number.isFinite(toMs)) {
    throw new TypeError('sinceMs and toMs must be finite numbers')
  }
  if (toMs < sinceMs || toMs < 0) {
    return []
  }

  const firstT = Math.max(0, Math.ceil((sinceMs + 1) / 1000) * 1000)
  const messages = []
  let seq = nextSeq

  for (let t = firstT; t <= toMs; t += 1000) {
    if (t % 3000 === 0) {
      messages.push(makeMessage('air_temperature', t, seq++, device, bootId))
      messages.push(makeMessage('humidity', t, seq++, device, bootId))
    }
    messages.push(makeMessage('illuminance', t, seq++, device, bootId))
  }

  return messages
}

export function createMockEnvironmentStream({
  prefillMs = DEFAULT_PREFILL_MS,
  tickMs = MOCK_TICK_MS,
  device = MOCK_DEVICE,
  bootId = MOCK_BOOT_ID,
} = {}) {
  const initialMessages = generateMockEnvMessages({
    sinceMs: -1,
    toMs: prefillMs,
    nextSeq: 0,
    device,
    bootId,
  })
  const listeners = new Set()
  let nextSeq = initialMessages.length
  let currentMs = initialMessages.at(-1)?.t_mono_ms ?? 0
  let timer = null

  return {
    device,
    bootId,
    initialMessages,

    subscribe(listener) {
      listeners.add(listener)
      return () => listeners.delete(listener)
    },

    start() {
      if (timer !== null) {
        return
      }
      timer = globalThis.setInterval(() => {
        const nextMs = currentMs + tickMs
        const batch = generateMockEnvMessages({
          sinceMs: currentMs,
          toMs: nextMs,
          nextSeq,
          device,
          bootId,
        })
        currentMs = nextMs
        nextSeq += batch.length
        for (const listener of [...listeners]) {
          listener(batch)
        }
      }, tickMs)
    },

    stop() {
      if (timer !== null) {
        globalThis.clearInterval(timer)
        timer = null
      }
    },
  }
}
