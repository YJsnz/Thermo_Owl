import { describe, expect, it } from 'vitest'
import { buildSparklineSegments } from '../src/views/environment/environmentSparkline.js'

describe('environment sparkline', () => {
  it('splits line data at missing values and preserves legal zero', () => {
    const lineData = [
      [0, 24],
      [1000, 24.2],
      [2000, null],
      [3000, 0],
      [4000, null],
      [5000, 25],
    ]

    expect(buildSparklineSegments(lineData)).toEqual([
      [
        [0, 24],
        [1000, 24.2],
      ],
      [[3000, 0]],
      [[5000, 25]],
    ])
  })

  it('returns no segments when the window has no valid readings', () => {
    expect(buildSparklineSegments([])).toEqual([])
    expect(
      buildSparklineSegments([
        [0, null],
        [1000, null],
      ]),
    ).toEqual([])
  })
})
