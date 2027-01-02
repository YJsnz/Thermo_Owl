export function computeNextMemoryId(list = [], minId = 20) {
  const maxExisting = Array.isArray(list)
    ? list.reduce((mx, item) => {
        const n = Number(item?.id)
        return Number.isFinite(n) && n > mx ? n : mx
      }, minId - 1)
    : minId - 1
  return maxExisting + 1
}
