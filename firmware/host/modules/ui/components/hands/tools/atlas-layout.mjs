export const SIDES = ['right', 'left']
export const SHAPES = ['fist', 'point', 'peace', 'open', 'side-open']
export const DIRECTIONS = ['up', 'up-right', 'right', 'down-right', 'down', 'down-left', 'left', 'up-left']

export function handAtlasCellSize(first, ...rest) {
  const { width, height } = first
  const cell = width / DIRECTIONS.length
  const rows = SIDES.length * SHAPES.length
  if (cell <= 0 || !Number.isInteger(cell) || height !== rows * cell) {
    throw new Error(
      `Expected a hand atlas of ${DIRECTIONS.length} columns by ${rows} rows of square cells, got ${width}x${height}`,
    )
  }
  for (const image of rest) {
    if (image.width !== width || image.height !== height) throw new Error('Hand atlas layer dimensions differ')
  }
  return cell
}
