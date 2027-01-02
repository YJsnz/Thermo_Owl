/**
 * Pure parser for /api/v1/thermal-scan/state responses.
 * Uses explicit done/total counters (never pre-allocated points.length) and
 * separates running, partial, completed, cancelled, failed, and idle states.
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

/**
 * Check real server /api/v1/thermal-scan/stop response contract.
 * HTTP 200 with device_confirmed:false (e.g. not_connected / timeout) is NOT confirmed.
 */
export function isStopConfirmed(res) {
  return Boolean(res && res.device_confirmed === true)
}

/**
 * Serialized scan lifecycle controller.
 * States: IDLE -> STARTING -> RUNNING -> STOPPING -> IDLE | UNKNOWN.
 * - Deduplicates concurrent stop() calls via a single shared inFlightStop promise.
 * - Requires device_confirmed === true on STOP responses before releasing to IDLE.
 * - Treats start() timeouts/network errors (non-4xx) as UNKNOWN instead of IDLE.
 */
export function createScanLifecycleController({
  getPhase,
  setPhase,
  startApi,
  stopApi,
}) {
  let cancelRequested = false
  let inFlightStop = null
  let opGen = 0

  async function runStopInternal(gen) {
    setPhase('STOPPING')
    try {
      const res = await stopApi()
      if (gen !== opGen) {
        return { ok: false, reason: 'superseded', phase: getPhase() }
      }
      if (!isStopConfirmed(res)) {
        setPhase('UNKNOWN')
        return { ok: false, reason: 'unconfirmed', phase: 'UNKNOWN', response: res }
      }
      setPhase('IDLE')
      return { ok: true, phase: 'IDLE', response: res }
    } catch (err) {
      if (gen !== opGen) {
        return { ok: false, reason: 'superseded', phase: getPhase() }
      }
      setPhase('UNKNOWN')
      return { ok: false, reason: 'stop_failed', phase: 'UNKNOWN', error: err }
    } finally {
      if (gen === opGen) {
        inFlightStop = null
      }
    }
  }

  async function start(payload) {
    if (getPhase() !== 'IDLE') {
      return { ok: false, reason: 'busy', phase: getPhase() }
    }
    const gen = ++opGen
    cancelRequested = false
    setPhase('STARTING')
    try {
      const result = await startApi(payload)
      if (cancelRequested) {
        if (!inFlightStop) {
          inFlightStop = runStopInternal(gen)
        }
        const stopRes = await inFlightStop
        return stopRes.ok
          ? { ok: false, reason: 'cancelled', phase: 'IDLE' }
          : { ok: false, reason: stopRes.reason, phase: stopRes.phase, error: stopRes.error }
      }
      setPhase('RUNNING')
      return { ok: true, result, phase: 'RUNNING' }
    } catch (err) {
      if (cancelRequested) {
        if (!inFlightStop) {
          inFlightStop = runStopInternal(gen)
        }
        const stopRes = await inFlightStop
        return stopRes.ok
          ? { ok: false, reason: 'cancelled', phase: 'IDLE' }
          : { ok: false, reason: stopRes.reason, phase: stopRes.phase, error: stopRes.error }
      }
      const status = Number(err?.status ?? 0)
      if (status >= 400 && status < 500) {
        // Explicit client/validation rejection: server did not start scanning.
        setPhase('IDLE')
        return { ok: false, reason: 'start_failed', phase: 'IDLE', error: err }
      }
      // Network error or timeout: server may have started scanning -> UNKNOWN.
      setPhase('UNKNOWN')
      return { ok: false, reason: 'start_unknown', phase: 'UNKNOWN', error: err }
    }
  }

  function stop() {
    const cur = getPhase()
    if (cur === 'IDLE') return Promise.resolve({ ok: true, phase: 'IDLE' })
    cancelRequested = true
    if (inFlightStop) return inFlightStop
    if (cur === 'STARTING') {
      setPhase('STOPPING')
      return Promise.resolve({ ok: true, phase: 'STOPPING', deferred: true })
    }
    const gen = ++opGen
    inFlightStop = runStopInternal(gen)
    return inFlightStop
  }

  function syncPhaseFromBackend(state) {
    const parsed = parseThermalScanState(state)
    if (parsed.phase === 'running') {
      setPhase('RUNNING')
    } else if (getPhase() === 'RUNNING' || getPhase() === 'UNKNOWN') {
      setPhase('IDLE')
    }
    return parsed
  }

  return { start, stop, syncPhaseFromBackend }
}
