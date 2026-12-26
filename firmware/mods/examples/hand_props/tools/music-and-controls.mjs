import {
  ACCENT,
  arc,
  ellipse,
  FILL,
  hand,
  line,
  newFrame,
  OUTLINE,
  polygon,
  rectangle,
  roundedRectangle,
} from './prop-drawing.mjs'

function bongos(beat) {
  const image = newFrame()
  const draw = image.getContext('2d')
  for (const [x, top, radius] of [
    [124, 197, 31],
    [190, 201, 25],
  ]) {
    const bottom = 233
    polygon(
      draw,
      [
        [x - radius, top],
        [x + radius, top],
        [x + radius - 7, bottom],
        [x - radius + 7, bottom],
      ],
      { fill: FILL, outline: OUTLINE, width: 3 },
    )
    for (const offset of [Math.floor(-radius / 2), Math.floor(radius / 2)]) {
      line(
        draw,
        [
          [x + offset, top + 9],
          [x + offset, bottom - 3],
        ],
        { fill: OUTLINE, width: 2 },
      )
    }
    ellipse(draw, [x - radius, top - 9, x + radius, top + 9], { fill: ACCENT, outline: OUTLINE, width: 3 })
    arc(draw, [x - radius + 5, top - 5, x + radius - 5, top + 5], 10, 170, { fill: OUTLINE })
  }

  const [leftY, rightY] = [
    [174, 179],
    [187, 175],
    [175, 176],
    [173, 191],
  ][beat]
  hand(image, 'left', 'side-open', 'down', [123, leftY], { size: 34 })
  hand(image, 'right', 'side-open', 'down', [191, rightY], { size: 34 })
  if (beat === 1) {
    line(
      draw,
      [
        [99, 180],
        [105, 185],
      ],
      { fill: ACCENT, width: 2 },
    )
    line(
      draw,
      [
        [95, 187],
        [102, 189],
      ],
      { fill: ACCENT, width: 2 },
    )
  } else if (beat === 3) {
    line(
      draw,
      [
        [211, 183],
        [217, 177],
      ],
      { fill: ACCENT, width: 2 },
    )
    line(
      draw,
      [
        [215, 189],
        [222, 185],
      ],
      { fill: ACCENT, width: 2 },
    )
  }
  return image
}

function turntable(stroke) {
  const image = newFrame()
  const draw = image.getContext('2d')
  roundedRectangle(draw, [88, 187, 232, 234], { radius: 7, fill: OUTLINE, outline: FILL, width: 3 })
  line(
    draw,
    [
      [91, 228],
      [229, 228],
    ],
    { fill: OUTLINE, width: 2 },
  )
  ellipse(draw, [96, 191, 181, 225], { fill: FILL, outline: OUTLINE, width: 3 })
  ellipse(draw, [104, 195, 173, 221], { outline: OUTLINE })
  ellipse(draw, [123, 200, 154, 216], { fill: OUTLINE, outline: ACCENT, width: 2 })
  ellipse(draw, [136, 206, 140, 210], { fill: FILL })
  line(
    draw,
    [
      [188, 192],
      [188, 225],
    ],
    { fill: FILL, width: 2 },
  )
  for (const x of [200, 218]) {
    ellipse(draw, [x - 4, 193, x + 4, 201], { outline: ACCENT, width: 2 })
  }
  line(
    draw,
    [
      [196, 217],
      [223, 217],
    ],
    { fill: FILL, width: 2 },
  )

  const angle = ([-152, -107, -58, -98][stroke] * Math.PI) / 180
  const labelX = Math.round(138 + 32 * Math.cos(angle))
  const labelY = Math.round(208 + 12 * Math.sin(angle))
  ellipse(draw, [labelX - 2, labelY - 2, labelX + 2, labelY + 2], { fill: ACCENT })
  const [palmOffset, roll, sliderX] = [
    [8, -23, 219],
    [5, -8, 214],
    [2, 11, 204],
    [3, 5, 211],
  ][stroke]
  roundedRectangle(draw, [sliderX - 4, 212, sliderX + 4, 222], { radius: 2, fill: ACCENT, outline: FILL, width: 2 })
  hand(image, 'left', 'side-open', 'down', [labelX + palmOffset, labelY - 9], { size: 32, roll })
  hand(image, 'right', 'point', 'down-left', [sliderX + 10, 205], { size: 24 })
  return image
}

function keyboard(press) {
  const image = newFrame()
  const draw = image.getContext('2d')
  roundedRectangle(draw, [89, 191, 231, 234], { radius: 7, fill: OUTLINE, outline: FILL, width: 3 })
  line(
    draw,
    [
      [92, 230],
      [228, 230],
    ],
    { fill: FILL, width: 2 },
  )
  const selectedColumn = [undefined, 3, undefined, 8][press]
  for (let row = 0; row < 3; row++) {
    for (let column = 0; column < 11; column++) {
      const x = 97 + 11 * column + 3 * (row % 2)
      const y = 197 + 8 * row
      const accented =
        (row === 0 && column === 0) || (row === 2 && column === 10) || (row === 1 && column === selectedColumn)
      rectangle(draw, [x, y, x + 8, y + 5], { fill: accented ? ACCENT : FILL, outline: OUTLINE })
    }
  }
  roundedRectangle(draw, [133, 220, 187, 226], { radius: 2, fill: FILL, outline: OUTLINE })
  const [leftLift, rightLift] = [
    [19, 12],
    [0, 16],
    [12, 18],
    [17, 0],
  ][press]
  hand(image, 'left', 'point', 'down-right', [124 + Math.floor(leftLift / 4), 193 - leftLift], { size: 32 })
  hand(image, 'right', 'point', 'down-left', [206 - Math.floor(rightLift / 4), 193 - rightLift], { size: 32 })
  return image
}

function joysticks(tilt) {
  const image = newFrame()
  const draw = image.getContext('2d')
  const [leftOffset, rightOffset] = [
    [-13, 3],
    [0, 12],
    [13, -5],
    [-4, -13],
  ][tilt]
  for (const [x, offset, side] of [
    [125, leftOffset, 'left'],
    [195, rightOffset, 'right'],
  ]) {
    roundedRectangle(draw, [x - 24, 211, x + 24, 234], { radius: 7, fill: FILL, outline: OUTLINE, width: 3 })
    line(
      draw,
      [
        [x - 19, 228],
        [x + 19, 228],
      ],
      { fill: OUTLINE, width: 2 },
    )
    ellipse(draw, [x - 10, 214, x + 10, 224], { fill: OUTLINE })
    const gripX = x + offset
    const gripY = 181 + Math.floor(Math.abs(offset) / 4)
    line(
      draw,
      [
        [x, 218],
        [gripX, gripY],
      ],
      { fill: OUTLINE, width: 9 },
    )
    line(
      draw,
      [
        [x, 216],
        [gripX, gripY],
      ],
      { fill: FILL, width: 3 },
    )
    roundedRectangle(draw, [gripX - 7, gripY - 10, gripX + 7, gripY + 3], {
      radius: 5,
      fill: ACCENT,
      outline: OUTLINE,
      width: 3,
    })
    const handX = Math.round(gripX - (offset * 16) / (218 - gripY))
    hand(image, side, 'fist', 'up', [handX, gripY + 16], { size: 28, roll: -offset })
  }
  return image
}

function steeringWheel(angle) {
  const image = newFrame()
  const draw = image.getContext('2d')
  const x = 160
  const y = 199
  const radius = 33
  ellipse(draw, [x - radius, y - radius, x + radius, y + radius], { outline: OUTLINE, width: 7 })
  arc(draw, [x - radius + 3, y - radius + 3, x + radius - 3, y + radius - 3], 0, 360, { fill: FILL })

  function rimPoint(degrees, distance) {
    const turn = ((angle + degrees) * Math.PI) / 180
    return [Math.round(x + distance * Math.cos(turn)), Math.round(y + distance * Math.sin(turn))]
  }

  for (const spoke of [-90, 30, 150]) {
    line(draw, [[x, y], rimPoint(spoke, radius - 2)], { fill: OUTLINE, width: 5 })
  }
  ellipse(draw, [x - 10, y - 9, x + 10, y + 9], { fill: FILL, outline: OUTLINE, width: 3 })
  line(draw, [rimPoint(-90, radius - 7), rimPoint(-90, radius + 1)], { fill: ACCENT, width: 3 })
  hand(image, 'left', 'fist', 'right', rimPoint(180, radius - 2), { size: 30, roll: -angle })
  hand(image, 'right', 'fist', 'left', rimPoint(0, radius - 2), { size: 30, roll: -angle })
  return image
}

export function frames() {
  return {
    'play-bongos': [160, 120, 160, 120].map((hold, pose) => [bongos(pose), hold]),
    'scratch-record': [160, 120, 200, 120].map((hold, pose) => [turntable(pose), hold]),
    'type-keyboard': [120, 120, 120, 120].map((hold, pose) => [keyboard(pose), hold]),
    'pilot-joysticks': [280, 200, 280, 200].map((hold, pose) => [joysticks(pose), hold]),
    'turn-wheel': [
      [-32, 280],
      [-4, 120],
      [32, 280],
      [4, 120],
    ].map(([angle, hold]) => [steeringWheel(angle), hold]),
  }
}
