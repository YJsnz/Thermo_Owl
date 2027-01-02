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

export function buildWsUrl(path = '/api/v1/ws/events') {
  const loc = globalThis.location
  if (!loc) {
    return `ws://127.0.0.1:8000${path}`
  }
  const proto = loc.protocol === 'https:' ? 'wss:' : 'ws:'
  return `${proto}//${loc.host}${path}`
}

function readControlToken() {
  if (typeof document === 'undefined') return ''
  const meta = document.querySelector('meta[name="thermo-token"]')
  return meta ? meta.getAttribute('content') || '' : ''
}

export async function fetchJson(path, options = {}) {
  const { timeoutMs = 5000, fetchImpl = globalThis.fetch, headers = {}, ...rest } = options
  if (typeof fetchImpl !== 'function') {
    throw new Error('fetch is unavailable in this environment')
  }
  const controller = new AbortController()
  const timer = setTimeout(() => controller.abort(), timeoutMs)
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
      throw new Error(`HTTP ${resp.status} for ${path}`)
    }
    return await resp.json()
  } finally {
    clearTimeout(timer)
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

export function fetchReplay(afterId = 0, limit = 200, opts) {
  return fetchJson(buildApiUrl('/api/v1/replay', { after_id: afterId, limit }), opts)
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

export function requestEnvironmentAdvice(snapshot, { timeoutMs = 4500, ...rest } = {}) {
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

export function requestSchedulerAgent(payload, { timeoutMs = 4500, ...rest } = {}) {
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

export function requestAssistantAgent(payload, { timeoutMs = 5000, ...rest } = {}) {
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

export function createTelemetryStream({
  onEvent = () => {},
  onStatus = () => {},
  wsFactory = (url) => new WebSocket(url),
  fetchImpl = globalThis.fetch,
  initialCursor = 0,
  baseDelayMs = 1000,
  maxDelayMs = 15000,
} = {}) {
  let cursor = initialCursor
  let seenIds = new Set()
  let ws = null
  let stopped = false
  let attempt = 0
  let reconnectTimer = null

  function ingest(ev) {
    if (!ev || typeof ev !== 'object') return
    const id = Number(ev.event_id ?? ev.id ?? 0)
    if (Number.isFinite(id) && id > 0) {
      if (seenIds.has(id)) return
      seenIds.add(id)
      if (seenIds.size > 2000) {
        const oldest = seenIds.values().next().value
        seenIds.delete(oldest)
      }
      if (id > cursor) cursor = id
    }
    onEvent(ev)
  }

  async function replayMissed() {
    if (cursor <= 0) return
    try {
      const data = await fetchReplay(cursor, 200, { fetchImpl })
      const items = Array.isArray(data?.items)
        ? data.items
        : Array.isArray(data?.events)
          ? data.events
          : Array.isArray(data)
            ? data
            : []
      for (const item of items) ingest(item)
    } catch {
      // Keep stream alive; next reconnect will retry cursor replay.
    }
  }

  function scheduleReconnect() {
    if (stopped) return
    const delay = Math.min(baseDelayMs * 2 ** attempt, maxDelayMs)
    attempt += 1
    onStatus('reconnecting')
    reconnectTimer = setTimeout(() => {
      connect()
    }, delay)
  }

  function connect() {
    if (stopped) return
    onStatus('connecting')
    try {
      ws = wsFactory(buildWsUrl('/api/v1/ws/events'))
    } catch {
      scheduleReconnect()
      return
    }
    ws.onopen = () => {
      attempt = 0
      onStatus('live')
      replayMissed()
    }
    ws.onmessage = (msg) => {
      try {
        ingest(JSON.parse(msg.data))
      } catch {
        // Ignore malformed frames
      }
    }
    ws.onerror = () => {
      onStatus('error')
    }
    ws.onclose = () => {
      if (!stopped) scheduleReconnect()
    }
  }

  return {
    start() {
      stopped = false
      connect()
    },
    stop() {
      stopped = true
      if (reconnectTimer) {
        clearTimeout(reconnectTimer)
        reconnectTimer = null
      }
      if (ws) {
        ws.close()
        ws = null
      }
      onStatus('stopped')
    },
    getCursor() {
      return cursor
    },
  }
}
