/**
 * Pure parser for /api/v1/thermal-scan/state responses.
 * Uses explicit done/total counters (never pre-allocated points.length) and
 * separates running, completed, cancelled, failed, and idle terminal states.
 */
export function parseThermalScanState(state) {
  if (!state || typeof state !== 'object') {
    return { phase: 'idle', done: 0, total: 0, error: null }
  }

  const total =
    typeof state.total === 'number' && Number.isFinite(state.total)
      ? Math.max(0, state.total)
      : typeof state.expected_points === 'number' && Number.isFinite(state.expected_points)
        ? Math.max(0, state.expected_points)
        : 0

  let done = 0
  if (typeof state.done === 'number' && Number.isFinite(state.done)) {
    done = Math.max(0, state.done)
  } else if (typeof state.completed_points === 'number' && Number.isFinite(state.completed_points)) {
    done = Math.max(0, state.completed_points)
  }

  const rawStatus = String(state.status ?? state.state ?? '').toLowerCase()
  const error = state.error ? String(state.error) : null

  if (state.running === true) {
    return { phase: 'running', done, total, error: null }
  }
  if (rawStatus === 'cancelled' || rawStatus === 'canceled' || rawStatus === 'stopped') {
    return { phase: 'cancelled', done, total, error }
  }
  if (rawStatus === 'failed' || rawStatus === 'error' || error) {
    return { phase: 'failed', done, total, error }
  }
  if (rawStatus === 'partial') {
    return { phase: 'partial', done, total, error }
  }
  if (rawStatus === 'completed' || rawStatus === 'done' || (total > 0 && done >= total)) {
    return { phase: 'completed', done, total, error: null }
  }
  return { phase: 'idle', done, total, error: null }
}
