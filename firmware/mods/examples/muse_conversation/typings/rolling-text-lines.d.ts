export class RollingTextLines {
  constructor(options: { width: number; rows: number; measure: (character: string) => number })
  clear(): void
  append(text: string): string[]
}
