/**
 * 把曲线数据切分为连续的有效片段，供迷你趋势线绘制。
 * null 表示缺测或过期，不能跨过它连接线段。
 */
export function buildSparklineSegments(lineData, maxPoints = 48) {
  if (!Array.isArray(lineData) || lineData.length === 0) {
    return []
  }

  const segments = []
  let current = null

  for (const point of lineData) {
    const isValid =
      Array.isArray(point) &&
      Number.isFinite(point[0]) &&
      point[1] !== null &&
      point[1] !== undefined

    if (!isValid) {
      if (current && current.length > 0) {
        segments.push(current)
        current = null
      }
      continue
    }

    if (current === null) {
      current = []
    }
    current.push([point[0], Number(point[1])])
  }

  if (current && current.length > 0) {
    segments.push(current)
  }
  if (segments.length === 0) {
    return []
  }

  const stride = Math.max(
    1,
    Math.ceil(lineData.length / Math.max(1, maxPoints)),
  )
  if (stride === 1) {
    return segments
  }

  return segments.map((segment) => {
    if (segment.length <= 2) {
      return segment
    }
    const sampled = []
    for (let index = 0; index < segment.length; index += stride) {
      sampled.push(segment[index])
    }
    const last = segment[segment.length - 1]
    if (sampled[sampled.length - 1][0] !== last[0]) {
      sampled.push(last)
    }
    return sampled
  })
}
