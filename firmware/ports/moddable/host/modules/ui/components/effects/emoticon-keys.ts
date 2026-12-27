export const EMOTICON_KEYS = [
  'heart',
  'angry',
  'sweat',
  'tear',
  'sleepy',
  'gloom',
  'thinking',
  'idea',
  'listening',
  'surprised',
  'blush',
  'shiver',
] as const

export type EmoticonKey = (typeof EMOTICON_KEYS)[number]
