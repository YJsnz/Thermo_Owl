export function seedEnvHistory(len = 120) {
  const out = []
  for (let i = 0; i < len; i += 1) {
    const t = i
    if (i >= 34 && i <= 40) {
      out.push({
        t,
        temp: null,
        lux: null,
        humidity: null,
        missing: true,
        label: 'INVALID',
      })
      continue
    }

    const baseLux = i < 68 ? 310 + Math.sin(i / 6) * 28 : 820 + Math.sin(i / 5) * 42
    const lux = Math.max(0, Math.round(baseLux + Math.cos(i * 1.7) * 14))

    let temp = 22.8 + Math.sin(i / 14) * 0.28 + Math.sin(i * 1.9) * 0.14
    let humidity = 56 + Math.cos(i / 16) * 1.6 + Math.sin(i * 1.3) * 0.9
    if (i >= 68) {
      const elapsed = i - 68
      temp += 3.6 * (1 - Math.exp(-elapsed / 12))
      humidity -= 8.8 * (1 - Math.exp(-elapsed / 14))
    }

    out.push({
      t,
      temp: Number(temp.toFixed(2)),
      lux,
      humidity: Number(Math.max(5, Math.min(99, humidity)).toFixed(1)),
      missing: false,
      label: null,
    })
  }
  return out
}

export function runKalmanCusum(
  rawBuffer,
  { R = 0.45, Q = 0.015, kSlack = 0.18, hThresh = 1.6, forecastLen = 30 } = {},
) {
  const rVar = Math.max(0.01, Number(R) || 0.45)
  const qVar = Math.max(0.001, Number(Q) || 0.015)
  const k = Math.max(0, Number(kSlack) || 0.18)
  const h = Math.max(0.2, Number(hThresh) || 1.6)

  let initialized = false
  let xT = 22.8
  let xV = 0
  let p00 = 0.4
  let p01 = 0
  let p10 = 0
  let p11 = 0.08

  let sPos = 0
  let sNeg = 0
  let alertCount = 0
  let missingCount = 0

  let emaLux = null
  let emaRh = null
  const LUX_ALPHA = 0.28
  const RH_ALPHA = 0.25

  const points = []
  const hindcasts = []
  const kfStates = []

  let prevT = null

  for (let i = 0; i < rawBuffer.length; i += 1) {
    const sample = rawBuffer[i]
    const curT = typeof sample?.t === 'number' && Number.isFinite(sample.t) ? sample.t : i
    const rawDt = prevT === null ? 1.0 : curT - prevT
    const isDuplicateT = prevT !== null && rawDt <= 0
    const dt = rawDt > 0 ? Math.max(0.1, Math.min(60, rawDt)) : 1.0
    if (prevT === null || rawDt > 0) prevT = curT
    const dt2 = dt * dt
    const dt3 = dt2 * dt
    const q00 = qVar * dt3 / 3
    const q01 = qVar * dt2 / 2
    const q11 = qVar * dt
    const isValid =
      !isDuplicateT &&
      sample != null &&
      !sample.missing &&
      typeof sample.temp === 'number' &&
      Number.isFinite(sample.temp)

    const rawLux =
      sample != null && !sample.missing && typeof sample.lux === 'number' && Number.isFinite(sample.lux)
        ? sample.lux
        : null
    const rawRh =
      sample != null && !sample.missing && typeof sample.humidity === 'number' && Number.isFinite(sample.humidity)
        ? sample.humidity
        : null

    if (rawLux === null) {
      emaLux = null
    } else {
      emaLux = emaLux === null ? rawLux : emaLux + LUX_ALPHA * (rawLux - emaLux)
    }

    if (rawRh === null) {
      emaRh = null
    } else {
      emaRh = emaRh === null ? rawRh : emaRh + RH_ALPHA * (rawRh - emaRh)
    }

    if (!isValid) {
      missingCount += 1
      let predT = xT
      let predV = xV
      let pp00 = p00
      let pp01 = p01
      let pp10 = p10
      let pp11 = p11

      if (initialized && !isDuplicateT) {
        // Predict only when measurement is missing and time advanced
        predT = xT + dt * xV
        predV = xV
        pp00 = p00 + dt * (p01 + p10) + dt2 * p11 + q00
        pp01 = p01 + dt * p11 + q01
        pp10 = p10 + dt * p11 + q01
        pp11 = p11 + q11
        xT = predT
        xV = predV
        p00 = pp00
        p01 = pp01
        p10 = pp10
        p11 = pp11
        kfStates.push({ xT, xV, p00, p01, p10, p11, predT, predV, pp00, pp01, pp10, pp11, dt })
      } else {
        kfStates.push(initialized ? { xT, xV, p00, p01, p10, p11, predT: xT, predV: xV, pp00: p00, pp01: p01, pp10: p10, pp11: p11, dt: isDuplicateT ? 0 : dt } : null)
      }

      points.push({
        t: sample?.t ?? i,
        rawTemp: null,
        lux: rawLux,
        luxSmooth: emaLux,
        humidity: rawRh,
        humiditySmooth: emaRh,
        missing: true,
        filtered: initialized ? xT : null,
        smoothed: initialized ? xT : null,
        velocity: initialized ? xV : 0,
        smoothedVelocity: initialized ? xV : 0,
        std: initialized ? Math.sqrt(Math.max(0, p00)) : 0,
        sPos,
        sNeg,
        sPosPeak: sPos,
        sNegPeak: sNeg,
        cusumDir: null,
      })
      continue
    }

    const z = sample.temp
    if (!initialized) {
      initialized = true
      xT = z
      xV = 0
      p00 = rVar * 0.5
      p01 = 0
      p10 = 0
      p11 = 0.04
      kfStates.push({
        xT,
        xV,
        p00,
        p01,
        p10,
        p11,
        predT: xT,
        predV: xV,
        pp00: p00,
        pp01: p01,
        pp10: p10,
        pp11: p11,
        dt: 1.0,
      })
      points.push({
        t: sample.t ?? i,
        rawTemp: z,
        lux: rawLux,
        luxSmooth: emaLux,
        humidity: rawRh,
        humiditySmooth: emaRh,
        missing: false,
        filtered: xT,
        smoothed: xT,
        velocity: xV,
        smoothedVelocity: xV,
        std: Math.sqrt(Math.max(0, p00)),
        sPos: 0,
        sNeg: 0,
        sPosPeak: 0,
        sNegPeak: 0,
        cusumDir: null,
      })
      continue
    }

    // Predict step: F = [[1, dt], [0, 1]] with continuous-time Q(dt)
    const predT = xT + dt * xV
    const predV = xV
    const pp00 = p00 + dt * (p01 + p10) + dt2 * p11 + q00
    const pp01 = p01 + dt * p11 + q01
    const pp10 = p10 + dt * p11 + q01
    const pp11 = p11 + q11

    // Innovation
    const innov = z - predT
    const S = pp00 + rVar

    // Two-sided CUSUM on innovation residual
    sPos = Math.max(0, sPos + innov - k)
    sNeg = Math.max(0, sNeg - innov - k)
    const sPosPeak = sPos
    const sNegPeak = sNeg

    let cusumDir = null
    if (sPos > h) {
      cusumDir = 'up'
      alertCount += 1
      sPos = h * 0.35
    } else if (sNeg > h) {
      cusumDir = 'down'
      alertCount += 1
      sNeg = h * 0.35
    }

    // Kalman gain K = P * H^T / S, H = [1, 0]
    const k0 = pp00 / S
    const k1 = pp10 / S

    xT = predT + k0 * innov
    xV = predV + k1 * innov

    // Update covariance
    p00 = Math.max(1e-6, (1 - k0) * pp00)
    p01 = (1 - k0) * pp01
    p10 = pp10 - k1 * pp00
    p11 = Math.max(1e-6, pp11 - k1 * pp01)

    kfStates.push({ xT, xV, p00, p01, p10, p11, predT, predV, pp00, pp01, pp10, pp11, dt })

    if (i >= 20 && i % 25 === 0 && i + 15 < rawBuffer.length) {
      const hPts = []
      for (let s = 1; s <= 15; s += 1) {
        hPts.push({ idx: i + s, value: xT + xV * s })
      }
      hindcasts.push({ startIndex: i, points: hPts })
    }

    points.push({
      t: sample.t ?? i,
      rawTemp: z,
      lux: rawLux,
      luxSmooth: emaLux,
      humidity: rawRh,
      humiditySmooth: emaRh,
      missing: false,
      filtered: xT,
      smoothed: xT,
      velocity: xV,
      smoothedVelocity: xV,
      std: Math.sqrt(Math.max(0, p00)),
      sPos,
      sNeg,
      sPosPeak,
      sNegPeak,
      cusumDir,
    })
  }

  // ===== Rauch-Tung-Striebel (RTS) 2x2 Backward Smoother =====
  if (kfStates.length >= 2) {
    let sNextT = null
    let sNextV = null
    for (let i = kfStates.length - 1; i >= 0; i -= 1) {
      const cur = kfStates[i]
      if (!cur) continue
      if (sNextT === null) {
        sNextT = cur.xT
        sNextV = cur.xV
        points[i].smoothed = cur.xT
        points[i].smoothedVelocity = cur.xV
        continue
      }
      const next = kfStates[i + 1]
      if (!next) {
        sNextT = cur.xT
        sNextV = cur.xV
        points[i].smoothed = cur.xT
        points[i].smoothedVelocity = cur.xV
        continue
      }
      // A = P_k * F(dt)^T, F(dt) = [[1, fDt], [0, 1]] -> F^T = [[1, 0], [fDt, 1]]
      const fDt = next.dt ?? 1.0
      const a00 = cur.p00 + cur.p01 * fDt
      const a01 = cur.p01
      const a10 = cur.p10 + cur.p11 * fDt
      const a11 = cur.p11

      // Invert predicted covariance P_{k+1|k}
      const det = next.pp00 * next.pp11 - next.pp01 * next.pp10
      if (!Number.isFinite(det) || Math.abs(det) < 1e-9) {
        sNextT = cur.xT
        sNextV = cur.xV
        points[i].smoothed = cur.xT
        points[i].smoothedVelocity = cur.xV
        continue
      }
      const inv00 = next.pp11 / det
      const inv01 = -next.pp01 / det
      const inv10 = -next.pp10 / det
      const inv11 = next.pp00 / det

      // Smoother gain G_k = A * P_{k+1|k}^{-1}
      const g00 = a00 * inv00 + a01 * inv10
      const g01 = a00 * inv01 + a01 * inv11
      const g10 = a10 * inv00 + a11 * inv10
      const g11 = a10 * inv01 + a11 * inv11

      const dT = sNextT - next.predT
      const dV = sNextV - next.predV
      const smT = cur.xT + g00 * dT + g01 * dV
      const smV = cur.xV + g10 * dT + g11 * dV

      sNextT = smT
      sNextV = smV
      points[i].smoothed = smT
      points[i].smoothedVelocity = smV
    }
  }

  // Generate +forecastLen horizon forecast ONLY when initialized from a real sample
  const forecast = []
  if (initialized) {
    let fT = xT
    let fV = xV
    let fp00 = p00
    let fp01 = p01
    let fp10 = p10
    let fp11 = p11
    const lastT = points.length > 0 ? points[points.length - 1].t : 0

    for (let step = 1; step <= forecastLen; step += 1) {
      fT += fV
      const np00 = fp00 + fp01 + fp10 + fp11 + qVar
      const np01 = fp01 + fp11
      const np10 = fp10 + fp11
      const np11 = fp11 + qVar * 0.22
      fp00 = np00
      fp01 = np01
      fp10 = np10
      fp11 = np11
      const std = Math.sqrt(Math.max(0, fp00))
      forecast.push({
        t: lastT + step,
        step,
        mean: fT,
        std,
        upper50: fT + 0.6745 * std,
        lower50: fT - 0.6745 * std,
        upper: fT + 1.96 * std,
        lower: fT - 1.96 * std,
      })
    }
  }

  const lastPoint = points[points.length - 1] ?? null

  return {
    points,
    forecast,
    hindcasts,
    summary: {
      latestTemp: lastPoint ? lastPoint.filtered : null,
      latestVelocity: lastPoint ? lastPoint.velocity : 0,
      latestRawTemp: lastPoint ? lastPoint.rawTemp : null,
      latestLux: lastPoint ? lastPoint.lux : null,
      latestHumidity: lastPoint ? lastPoint.humidity : null,
      sPos: lastPoint ? lastPoint.sPos : 0,
      sNeg: lastPoint ? lastPoint.sNeg : 0,
      alertCount,
      missingCount,
      forecastEndMean: forecast.length > 0 ? forecast[forecast.length - 1].mean : null,
      forecastEndStd: forecast.length > 0 ? forecast[forecast.length - 1].std : 0,
    },
  }
}
