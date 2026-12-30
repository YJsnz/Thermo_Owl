import { compareSamples } from './environmentSeries.js'

export const HISTORY_MAX_WINDOW_MS = 2 * 60 * 60 * 1000

export function createEnvironmentHistory(maxWindowMs = HISTORY_MAX_WINDOW_MS) {
  return {
    device: null,
    bootId: null,
    messages: [],
    seqs: new Set(),
    maxWindowMs,
  }
}

export function appendEnvironmentMessages(history, incoming) {
  const batch = Array.isArray(incoming) ? incoming : [incoming]
  const next = {
    device: history.device,
    bootId: history.bootId,
    messages: history.messages.slice(),
    seqs: new Set(history.seqs),
    maxWindowMs: history.maxWindowMs,
  }

  for (const sample of batch) {
    if (!sample) {
      continue
    }
    if (next.device === null) {
      next.device = sample.device
      next.bootId = sample.boot_id
    } else if (sample.device !== next.device || sample.boot_id !== next.bootId) {
      // 页面只展示当前设备与启动会话；收到新的会话时丢弃旧曲线。
      next.device = sample.device
      next.bootId = sample.boot_id
      next.messages = []
      next.seqs = new Set()
    }

    if (next.seqs.has(sample.seq)) {
      continue
    }
    next.seqs.add(sample.seq)
    next.messages.push(sample)
  }

  next.messages.sort(compareSamples)

  if (next.messages.length > 0) {
    const latestMs = next.messages[next.messages.length - 1].t_mono_ms
    const earliestMs = latestMs - next.maxWindowMs
    if (next.messages[0].t_mono_ms < earliestMs) {
      next.messages = next.messages.filter((sample) => sample.t_mono_ms >= earliestMs)
    }
    next.seqs = new Set(next.messages.map((sample) => sample.seq))
  }

  return next
}
