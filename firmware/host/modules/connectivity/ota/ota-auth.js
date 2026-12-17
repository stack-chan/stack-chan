/**
 * Compare an OTA key without short-circuiting on the first mismatch.
 * @param {string} expected
 * @param {string} provided
 */
export function keysMatch(expected, provided) {
  if (typeof expected !== 'string' || typeof provided !== 'string') return false
  if (expected.length === 0 || expected.length !== provided.length) return false
  let mismatch = 0
  for (let i = 0; i < expected.length; i++) mismatch |= expected.charCodeAt(i) ^ provided.charCodeAt(i)
  return mismatch === 0
}

/**
 * Read the OTA key from a query string (`key=…`) or `x-ota-key` header.
 * @param {{ query?: string, path?: string, headers?: { get?: (name: string) => string | undefined } }} request
 */
export function extractOtaKey(request) {
  const header = request.headers?.get?.('x-ota-key')
  if (typeof header === 'string' && header.length) return header

  let query = typeof request.query === 'string' ? request.query : ''
  if (!query && typeof request.path === 'string') {
    const queryIndex = request.path.indexOf('?')
    if (queryIndex >= 0) query = request.path.slice(queryIndex + 1)
  }
  if (!query) return undefined

  for (const part of query.split('&')) {
    const eq = part.indexOf('=')
    const name = eq < 0 ? part : part.slice(0, eq)
    if (name !== 'key') continue
    return eq < 0 ? '' : decodeURIComponent(part.slice(eq + 1))
  }
  return undefined
}
