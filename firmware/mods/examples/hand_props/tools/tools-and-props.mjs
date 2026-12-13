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
  roundedRectangle,
} from './prop-drawing.mjs'

function camera(y, flash) {
  const image = newFrame()
  const draw = image.getContext('2d')
  roundedRectangle(draw, [125, y - 18, 137, y - 12], { radius: 2, fill: OUTLINE })
  polygon(
    draw,
    [
      [149, y - 14],
      [153, y - 22],
      [167, y - 22],
      [173, y - 14],
    ],
    {
      fill: FILL,
      outline: OUTLINE,
      width: 3,
    },
  )
  roundedRectangle(draw, [121, y - 15, 199, y + 17], { radius: 6, fill: FILL, outline: OUTLINE, width: 3 })
  ellipse(draw, [142, y - 18, 178, y + 18], { fill: OUTLINE, outline: FILL, width: 3 })
  ellipse(draw, [148, y - 12, 172, y + 12], { outline: FILL, width: 2 })
  arc(draw, [152, y - 8, 168, y + 8], 180, 265, { fill: ACCENT, width: 2 })
  roundedRectangle(draw, [182, y - 9, 192, y - 3], { radius: 2, fill: ACCENT })
  const shutterHand = flash ? [118, y - 9] : [115, y - 12]
  hand(image, 'left', 'point', 'up-right', shutterHand, { size: 28 })
  hand(image, 'right', 'fist', 'left', [198, y + 5], { size: 27 })
  if (flash) {
    polygon(
      draw,
      [
        [190, y - 39],
        [193, y - 30],
        [202, y - 27],
        [193, y - 24],
        [190, y - 15],
        [187, y - 24],
        [178, y - 27],
        [187, y - 30],
      ],
      { fill: ACCENT },
    )
    line(
      draw,
      [
        [205, y - 36],
        [213, y - 40],
      ],
      { fill: ACCENT, width: 2 },
    )
  }
  return image
}

function whiskBowl(sweep) {
  const image = newFrame()
  const draw = image.getContext('2d')
  ellipse(draw, [110, 189, 210, 233], { fill: FILL, outline: OUTLINE, width: 3 })
  ellipse(draw, [108, 190, 212, 214], { fill: ACCENT, outline: OUTLINE, width: 3 })
  arc(draw, [122, 221, 198, 229], 10, 170, { fill: ACCENT, width: 2 })

  const [gripX, gripY, neckX, tipX] = [
    [181, 166, 163, 150],
    [191, 164, 179, 173],
    [198, 172, 190, 184],
    [187, 176, 180, 163],
  ][sweep]
  const handle = [
    [gripX + 10, gripY - 11],
    [neckX, 192],
  ]
  line(draw, handle, { fill: OUTLINE, width: 8 })
  line(draw, handle, { fill: ACCENT, width: 3 })
  for (const spread of [5, 10, 16]) {
    const halfSpread = Math.floor(spread / 2)
    line(
      draw,
      [
        [neckX, 190],
        [tipX - spread, 201],
        [tipX - halfSpread, 207],
        [tipX + halfSpread, 209],
        [tipX + spread, 205],
        [neckX, 190],
      ],
      { fill: OUTLINE, width: 2, joint: 'round' },
    )
  }
  arc(draw, [108, 190, 212, 214], 0, 180, { fill: OUTLINE, width: 3 })
  if (sweep % 2) {
    arc(draw, [tipX - 29, 196, tipX - 9, 203], 0, 170, { fill: OUTLINE, width: 2 })
  }
  hand(image, 'left', 'side-open', 'up-right', [109, 202], { size: 28 })
  hand(image, 'right', 'fist', 'down-left', [gripX, gripY], { size: 31, roll: 10 })
  return image
}

function paintBrush(stroke) {
  const image = newFrame()
  const draw = image.getContext('2d')
  polygon(
    draw,
    [
      [122, 190],
      [205, 185],
      [220, 226],
      [111, 233],
    ],
    { fill: FILL, outline: OUTLINE, width: 3 },
  )
  line(
    draw,
    [
      [218, 229],
      [115, 236],
    ],
    { fill: OUTLINE, width: 2 },
  )
  const [dabX, dabY] = [
    [139, 215],
    [152, 202],
    [170, 204],
    [181, 213],
  ][stroke]
  const mark = [
    [134, 219],
    [139, 215],
    [145, 208],
    [152, 202],
    [160, 201],
    [170, 204],
    [177, 210],
    [181, 213],
  ]
  line(draw, mark.slice(0, 2 * stroke + 2), { fill: ACCENT, width: 4, joint: 'round' })
  if (stroke >= 2) {
    ellipse(draw, [162, 212, 166, 216], { fill: ACCENT })
  }

  const handle = [
    [dabX + 27, dabY - 44],
    [dabX + 7, dabY - 10],
  ]
  line(draw, handle, { fill: OUTLINE, width: 7 })
  line(draw, handle, { fill: FILL, width: 3 })
  polygon(
    draw,
    [
      [dabX - 2, dabY + 1],
      [dabX + 2, dabY - 14],
      [dabX + 10, dabY - 15],
      [dabX + 11, dabY - 8],
    ],
    {
      fill: ACCENT,
    },
  )
  line(
    draw,
    [
      [dabX + 3, dabY - 9],
      [dabX + 8, dabY - 7],
    ],
    { fill: FILL, width: 2 },
  )
  hand(image, 'left', 'open', 'right', [118, 218], { size: 26, roll: 10 })
  hand(image, 'right', 'fist', 'down-left', [dabX + 17, dabY - 27], { size: 26, roll: 8 })
  return image
}

function wateringCan() {
  const image = newFrame()
  const draw = image.getContext('2d')
  ellipse(draw, [88, 188, 113, 213], { outline: ACCENT, width: 4 })
  polygon(
    draw,
    [
      [141, 200],
      [161, 179],
      [172, 177],
      [172, 183],
      [164, 187],
      [146, 212],
    ],
    {
      fill: ACCENT,
      outline: OUTLINE,
      width: 3,
    },
  )
  roundedRectangle(draw, [101, 184, 148, 219], { radius: 8, fill: ACCENT, outline: OUTLINE, width: 3 })
  ellipse(draw, [108, 179, 141, 190], { fill: OUTLINE, outline: ACCENT, width: 3 })
  arc(draw, [109, 194, 138, 209], 20, 165, { fill: OUTLINE, width: 2 })
  hand(image, 'left', 'fist', 'right', [94, 200], { size: 27, roll: 7 })
  return image
}

function waterPlant(tilt, drops, can) {
  const image = newFrame()
  const draw = image.getContext('2d')
  draw.save()
  draw.imageSmoothingEnabled = false
  draw.translate(94, 200)
  draw.rotate((tilt * Math.PI) / 180)
  draw.drawImage(can, -94, -200)
  draw.restore()

  line(
    draw,
    [
      [204, 210],
      [204, 183],
    ],
    { fill: FILL, width: 3 },
  )
  polygon(
    draw,
    [
      [204, 199],
      [192, 197],
      [185, 185],
      [197, 186],
      [204, 192],
    ],
    { fill: FILL },
  )
  polygon(
    draw,
    [
      [204, 194],
      [214, 181],
      [228, 181],
      [220, 192],
      [210, 196],
    ],
    { fill: FILL },
  )
  polygon(
    draw,
    [
      [185, 208],
      [223, 208],
      [218, 233],
      [190, 233],
    ],
    { fill: OUTLINE },
  )
  roundedRectangle(draw, [182, 204, 226, 215], { radius: 3, fill: OUTLINE })
  for (const [x, y] of drops) {
    ellipse(draw, [x, y, x + 2, y + 4], { fill: ACCENT })
  }
  return image
}

function leaf(draw, x, y, scale) {
  const points = [
    [0, 0],
    [-6, 1],
    [-8, -2],
    [-6, -6],
    [-1, -9],
    [7, -9],
    [5, -4],
  ]
  polygon(
    draw,
    points.map(([dx, dy]) => [x + dx * scale, y + dy * scale]),
    {
      fill: ACCENT,
      outline: OUTLINE,
      width: scale,
    },
  )
  line(
    draw,
    [
      [x - 5 * scale, y + 3 * scale],
      [x + 3 * scale, y - 6 * scale],
    ],
    { fill: OUTLINE, width: scale },
  )
}

function magnifier(sweep) {
  const image = newFrame()
  const draw = image.getContext('2d')
  polygon(
    draw,
    [
      [118, 198],
      [190, 197],
      [198, 226],
      [113, 231],
    ],
    { fill: FILL, outline: OUTLINE, width: 3 },
  )
  leaf(draw, 155, 217, 1)
  const [x, y] = [
    [134, 181],
    [147, 190],
    [155, 195],
    [168, 191],
  ][sweep]
  const handle = [
    [x + 11, y + 12],
    [x + 36, y + 36],
  ]
  line(draw, handle, { fill: OUTLINE, width: 11 })
  line(draw, handle, { fill: FILL, width: 5 })
  ellipse(draw, [x - 21, y - 21, x + 21, y + 21], { fill: OUTLINE, outline: FILL, width: 3 })
  arc(draw, [x - 16, y - 16, x + 16, y + 16], 180, 257, { fill: FILL, width: 2 })
  if (sweep >= 1) {
    leaf(draw, x, y + 8, 2)
  }
  hand(image, 'right', 'fist', 'up-left', [x + 30, y + 28], { size: 26 })
  return image
}

export function frames() {
  const can = wateringCan()
  return {
    'take-photo': [
      [camera(201, false), 520],
      [camera(188, false), 160],
      [camera(182, true), 120],
      [camera(182, false), 360],
    ],
    'whisk-bowl': [120, 120, 120, 120].map((hold, pose) => [whiskBowl(pose), hold]),
    'paint-brush': [320, 160, 160, 520].map((hold, pose) => [paintBrush(pose), hold]),
    'water-plant': [
      [waterPlant(0, [], can), 480],
      [
        waterPlant(
          16,
          [
            [177, 202],
            [179, 209],
            [183, 215],
          ],
          can,
        ),
        160,
      ],
      [
        waterPlant(
          22,
          [
            [175, 211],
            [178, 218],
            [185, 218],
          ],
          can,
        ),
        320,
      ],
      [
        waterPlant(
          22,
          [
            [177, 214],
            [180, 220],
            [188, 216],
          ],
          can,
        ),
        240,
      ],
    ],
    'use-magnifier': [400, 160, 560, 200].map((hold, pose) => [magnifier(pose), hold]),
  }
}
