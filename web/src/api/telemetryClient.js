/**
 * Same-origin REST + WebSocket cursor-replay client for Thermo_Owl FastAPI server.
 */

export function buildApiUrl(path, query = {}) {
  const base = path.startsWith('/') ? path : `/${path}`
  const params = new URLSearchParams()
  for (const [k, v] of Object.entries(query)) {
    if (v !== undefined && v !== null && v !== '') {
      params.set(k, String(v))
    }
  }
  const qs = params.toString()
  return qs ? `${base}?${qs}` : base
}

export function buildWsUrl(path = '/api/v1/ws/events', query = {}) {
  const basePath = buildApiUrl(path, query)
  const loc = globalThis.location
  if (!loc) {
    return `ws://127.0.0.1:8000${basePath}`
  }
  const proto = loc.protocol === 'https:' ? 'wss:' : 'ws:'
  return `${proto}//${loc.host}${basePath}`
}

function readControlToken() {
  if (typeof document === 'undefined') return ''
  const meta = document.querySelector('meta[name="thermo-token"]')
  return meta ? meta.getAttribute('content') || '' : ''
}

export async function fetchJson(path, options = {}) {
  const { timeoutMs = 5000, fetchImpl = globalThis.fetch, headers = {}, signal, ...rest } = options
  if (typeof fetchImpl !== 'function') {
    throw new Error('fetch is unavailable in this environment')
  }
  const controller = new AbortController()
  const timer = setTimeout(() => controller.abort(), timeoutMs)
  const onExternalAbort = () => controller.abort()
  if (signal) {
    if (signal.aborted) {
      controller.abort()
    } else {
      signal.addEventListener('abort', onExternalAbort, { once: true })
    }
  }
  const token = readControlToken()
  try {
    const resp = await fetchImpl(path, {
      ...rest,
      signal: controller.signal,
      headers: {
        Accept: 'application/json',
        ...(token ? { 'X-Thermo-Token': token } : {}),
        ...headers,
      },
    })
    if (!resp.ok) {
      let detail = ''
      try {
        const errBody = await resp.json()
        if (errBody?.detail) detail = `: ${String(errBody.detail)}`
      } catch {
        // non-JSON error body
      }
      throw new Error(`HTTP ${resp.status} for ${path}${detail}`)
    }
    return await resp.json()
  } finally {
    clearTimeout(timer)
    if (signal) {
      signal.removeEventListener('abort', onExternalAbort)
    }
  }
}

export function fetchHealth(opts) {
  return fetchJson('/api/v1/health', opts)
}

export function fetchEnv(query = {}, opts) {
  return fetchJson(buildApiUrl('/api/v1/env', query), opts)
}

export function fetchDevices(opts) {
  return fetchJson('/api/v1/devices', opts)
}

export function fetchReplay(afterId = 0, limit = 200, opts = {}) {
  const { device, ...rest } = opts || {}
  return fetchJson(
    buildApiUrl('/api/v1/events', { after_id: afterId, limit, device }),
    rest,
  )
}

export function fetchExperiments(opts) {
  return fetchJson('/api/v1/experiments', opts)
}

export function fetchThermalState(opts) {
  return fetchJson('/api/v1/thermal-scan/state', opts)
}

export function fetchGimbalStatus(opts) {
  return fetchJson('/api/v1/gimbal/status', opts)
}

export function initSession(opts) {
  return fetchJson('/api/v1/session', opts)
}

export function fetchGimbalPorts(opts) {
  return fetchJson('/api/v1/gimbal/ports', opts)
}

export function connectGimbal(port, baud = 115200, opts = {}) {
  return fetchJson('/api/v1/gimbal/connect', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ port, baud }),
    ...opts,
  })
}

export function disconnectGimbal(opts = {}) {
  return fetchJson('/api/v1/gimbal/disconnect', { method: 'POST', ...opts })
}

export function initGimbal(opts = {}) {
  return fetchJson('/api/v1/gimbal/init', { method: 'POST', ...opts })
}

export function armGimbal(opts = {}) {
  return fetchJson('/api/v1/gimbal/arm', { method: 'POST', ...opts })
}

export function homeGimbal(opts = {}) {
  return fetchJson('/api/v1/gimbal/home', { method: 'POST', ...opts })
}

export function jogGimbal(dpan_deg, dtilt_deg, opts = {}) {
  return fetchJson('/api/v1/gimbal/jog', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ dpan_deg, dtilt_deg }),
    ...opts,
  })
}

export function setGimbalSpeed(deg_s, opts = {}) {
  return fetchJson('/api/v1/gimbal/sqspeed', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ deg_s }),
    ...opts,
  })
}

export function sendGimbalRaw(command, opts = {}) {
  return fetchJson('/api/v1/gimbal/raw', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ command }),
    ...opts,
  })
}

export function startThermalScanApi(payload = {}, opts = {}) {
  return fetchJson('/api/v1/thermal-scan/start', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(payload),
    ...opts,
  })
}

export function stopThermalScanApi(opts = {}) {
  return fetchJson('/api/v1/thermal-scan/stop', { method: 'POST', ...opts })
}

export function fetchCalibrationVersions(opts = {}) {
  return fetchJson('/api/v1/calibration/versions', opts)
}

export function aimGimbal(pan_deg, tilt_deg, opts = {}) {
  return fetchJson('/api/v1/gimbal/aim', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ pan_deg, tilt_deg }),
    ...opts,
  })
}

export function readGimbalIr(opts = {}) {
  return fetchJson('/api/v1/gimbal/ir', opts)
}

export function setGimbalIrOffset(dpan_deg, dtilt_deg, opts = {}) {
  return fetchJson('/api/v1/gimbal/ir-offset', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ dpan_deg, dtilt_deg }),
    ...opts,
  })
}

export function solveCalibrationHomography(corners, center_point = null, opts = {}) {
  return fetchJson('/api/v1/calibration/solve-homography', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ corners, center_point }),
    ...opts,
  })
}

export function applyGimbalHomography(payload = {}, opts = {}) {
  return fetchJson('/api/v1/gimbal/apply-homography', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(payload),
    ...opts,
  })
}

export function drawGimbalSquare(laps = 1, opts = {}) {
  return fetchJson('/api/v1/gimbal/square', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ laps }),
    ...opts,
  })
}

export function checkGimbalCorners(opts = {}) {
  return fetchJson('/api/v1/gimbal/corners', { method: 'POST', ...opts })
}

export function fetchThermalHistory(opts = {}) {
  return fetchJson('/api/v1/thermal-scan/history', opts)
}

export function fetchThermalHistoryItem(scanId, opts = {}) {
  return fetchJson(`/api/v1/thermal-scan/history/${encodeURIComponent(scanId)}`, opts)
}

export function saveCalibrationApi(payload = {}, opts = {}) {
  return fetchJson('/api/v1/calibration/save', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(payload),
    ...opts,
  })
}

export function requestEnvironmentAdvice(snapshot, { timeoutMs = 16000, ...rest } = {}) {
  return fetchJson('/api/v1/assistant/environment-advice', {
    method: 'POST',
    timeoutMs,
    headers: {
      'Content-Type': 'application/json',
    },
    body: JSON.stringify(snapshot),
    ...rest,
  })
}

export function requestSchedulerAgent(payload, { timeoutMs = 16000, ...rest } = {}) {
  return fetchJson('/api/v1/assistant/scheduler-agent', {
    method: 'POST',
    timeoutMs,
    headers: {
      'Content-Type': 'application/json',
    },
    body: JSON.stringify(payload),
    ...rest,
  })
}

export function requestAssistantAgent(payload, { timeoutMs = 16000, ...rest } = {}) {
  return fetchJson('/api/v1/assistant/chat', {
    method: 'POST',
    timeoutMs,
    headers: {
      'Content-Type': 'application/json',
    },
    body: JSON.stringify(payload),
    ...rest,
  })
}

export function fetchAssistantConfig(opts = {}) {
  return fetchJson('/api/v1/assistant/config', opts)
}

export function saveAssistantConfig(payload, opts = {}) {
  return fetchJson('/api/v1/assistant/config', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(payload),
    ...opts,
  })
}

export function testAssistantConfig(opts = {}) {
  return fetchJson('/api/v1/assistant/test', {
    method: 'POST',
    timeoutMs: 10000,
    ...opts,
  })
}

function eventIdOf(ev) {
  const id = Number(ev?.event_id ?? ev?.id ?? 0)
  return Number.isFinite(id) && id > 0 ? id : 0
}

export function createTelemetryStream({
  onEvent = () => {},
  onStatus = () => {},
  wsFactory = (url) => new WebSocket(url),
  fetchImpl = globalThis.fetch,
  initialCursor = 0,
  baseDelayMs = 1000,
  maxDelayMs = 15000,
  pageLimit = 200,
  maxReplayPages = 50,
} = {}) {
  let cursor = initialCursor
  let seenIds = new Set()
  let ws = null
  let stopped = false
  let attempt = 0
  let replayAttempt = 0
  let reconnectTimer = null
  let replayTimer = null
  let generation = 0
  let replaying = false
  let gapBlocked = false
  let liveBuffer = []
  let liveBufferOverflowed = false
  let replayController = null

  function clearReplayTimer() {
    if (replayTimer) {
      clearTimeout(replayTimer)
      replayTimer = null
    }
  }

  function scheduleReplayRetry(gen) {
    if (stopped || gen !== generation) return
    clearReplayTimer()
    const delay = Math.min(baseDelayMs * 2 ** replayAttempt, maxDelayMs)
    replayAttempt += 1
    replayTimer = setTimeout(() => {
      replayTimer = null
      if (!stopped && gen === generation && ws) {
        replaying = true
        onStatus('replaying')
        replayMissed(gen)
      }
    }, delay)
  }

  function ingest(ev) {
    if (!ev || typeof ev !== 'object') return
    const id = eventIdOf(ev)
    if (id > 0) {
      // Strictly monotonic cursor: never re-deliver or rewind to id <= cursor even after seenIds eviction.
      if (id <= cursor || seenIds.has(id)) return
      seenIds.add(id)
      if (seenIds.size > 2000) {
        const oldest = seenIds.values().next().value
        seenIds.delete(oldest)
      }
      cursor = id
    }
    onEvent(ev)
  }

  async function replayMissed(gen) {
    let pageCursor = cursor
    const controller = new AbortController()
    replayController = controller
    const replayed = []
    let truncated = false

    try {
      for (let page = 0; page < maxReplayPages; page += 1) {
        if (stopped || gen !== generation || controller.signal.aborted) return
        const data = await fetchReplay(pageCursor, pageLimit, {
          fetchImpl,
          signal: controller.signal,
        })
        if (stopped || gen !== generation || controller.signal.aborted) return

        const items = Array.isArray(data?.items)
          ? data.items
          : Array.isArray(data?.events)
            ? data.events
            : Array.isArray(data)
              ? data
              : []
        for (const item of items) {
          replayed.push(item)
        }

        const lastItemId = items.length > 0 ? eventIdOf(items[items.length - 1]) : pageCursor
        const nextCursor = Number(data?.next_cursor ?? lastItemId)
        if (
          items.length < pageLimit ||
          !Number.isFinite(nextCursor) ||
          nextCursor <= pageCursor
        ) {
          break
        }
        pageCursor = nextCursor
        if (page === maxReplayPages - 1) {
          truncated = true
        }
      }

      if (stopped || gen !== generation || controller.signal.aborted) return

      if (truncated) {
        // Keep cursor strictly at the contiguous verified boundary; prune already-committed liveBuffer items.
        replaying = false
        gapBlocked = true
        for (const item of replayed) {
          ingest(item)
        }
        liveBuffer = liveBuffer.filter((ev) => {
          const id = eventIdOf(ev)
          return id === 0 || id > cursor
        })
        onStatus('degraded')
        scheduleReplayRetry(gen)
        return
      }

      for (const item of replayed) {
        ingest(item)
      }

      if (liveBufferOverflowed) {
        // Events may have been dropped from liveBuffer while replay was in flight; do not jump over them.
        liveBuffer = []
        liveBufferOverflowed = false
        replaying = false
        gapBlocked = true
        onStatus('degraded')
        scheduleReplayRetry(gen)
        return
      }

      const remaining = liveBuffer
        .filter((ev) => {
          const id = eventIdOf(ev)
          return id === 0 || id > cursor
        })
        .map((ev, index) => ({ ev, index, id: eventIdOf(ev) }))
        .sort((a, b) => {
          if (a.id > 0 && b.id > 0 && a.id !== b.id) return a.id - b.id
          return a.index - b.index
        })
        .map((x) => x.ev)

      replayAttempt = 0
      liveBuffer = []
      liveBufferOverflowed = false
      replaying = false
      gapBlocked = false
      for (const item of remaining) {
        ingest(item)
      }
      onStatus('live')
    } catch {
      if (stopped || gen !== generation) return
      replaying = false
      gapBlocked = true
      onStatus('degraded')
      scheduleReplayRetry(gen)
    } finally {
      if (replayController === controller) {
        replayController = null
      }
    }
  }

  function scheduleReconnect(gen) {
    if (stopped || gen !== generation) return
    const delay = Math.min(baseDelayMs * 2 ** attempt, maxDelayMs)
    attempt += 1
    onStatus('reconnecting')
    reconnectTimer = setTimeout(() => {
      if (!stopped && gen === generation) {
        connect(gen)
      }
    }, delay)
  }

  function connect(gen) {
    if (stopped || gen !== generation) return
    onStatus('connecting')
    const token = readControlToken()
    const wsUrl = buildWsUrl('/api/v1/ws/events', {
      after_id: cursor > 0 ? cursor : 0,
      ...(token ? { token } : {}),
    })
    let sock = null
    try {
      sock = wsFactory(wsUrl)
    } catch {
      scheduleReconnect(gen)
      return
    }
    ws = sock
    sock.onopen = () => {
      if (stopped || gen !== generation || ws !== sock) return
      attempt = 0
      replayAttempt = 0
      replaying = true
      liveBuffer = []
      liveBufferOverflowed = false
      onStatus('replaying')
      replayMissed(gen)
    }
    sock.onmessage = (msg) => {
      if (stopped || gen !== generation || ws !== sock) return
      try {
        const parsed = JSON.parse(msg.data)
        if (replaying || gapBlocked) {
          const id = eventIdOf(parsed)
          if (id > 0 && id <= cursor) return
          liveBuffer.push(parsed)
          if (liveBuffer.length > 2000) {
            liveBuffer.shift()
            liveBufferOverflowed = true
          }
        } else {
          ingest(parsed)
        }
      } catch {
        // Ignore malformed frames
      }
    }
    sock.onerror = () => {
      if (stopped || gen !== generation || ws !== sock) return
      onStatus('error')
    }
    sock.onclose = () => {
      if (stopped || gen !== generation || ws !== sock) return
      clearReplayTimer()
      if (replayController) {
        replayController.abort()
        replayController = null
      }
      liveBuffer = []
      liveBufferOverflowed = false
      replaying = false
      generation += 1
      scheduleReconnect(generation)
    }
  }

  function teardown() {
    clearReplayTimer()
    if (reconnectTimer) {
      clearTimeout(reconnectTimer)
      reconnectTimer = null
    }
    if (replayController) {
      replayController.abort()
      replayController = null
    }
    if (ws) {
      const prev = ws
      ws = null
      prev.close()
    }
    liveBuffer = []
    liveBufferOverflowed = false
    replaying = false
    gapBlocked = false
  }

  return {
    start() {
      teardown()
      generation += 1
      stopped = false
      connect(generation)
    },
    stop() {
      stopped = true
      generation += 1
      teardown()
      onStatus('stopped')
    },
    getCursor() {
      return cursor
    },
  }
}
