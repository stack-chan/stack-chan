export function neckRotation(value) {
  if (!value || typeof value !== 'object') return undefined
  const { y, p } = value
  if (!Number.isFinite(y) || !Number.isFinite(p)) return undefined
  return { y, p, r: 0 }
}
