import assert from 'node:assert/strict'
import {spawn} from 'node:child_process'
import {createHash} from 'node:crypto'
import {once} from 'node:events'
import http from 'node:http'
import {createInterface} from 'node:readline'

const server = http.createServer()
const sockets = new Set()
let peer
server.on('upgrade', (request, socket) => {
  const digest = createHash('sha1').update(request.headers['sec-websocket-key'] + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64')
  socket.write(['HTTP/1.1 101 Switching Protocols', 'Upgrade: websocket', 'Connection: Upgrade', 'Sec-WebSocket-Accept: ' + digest, '', ''].join('\r\n'))
  sockets.add(socket)
  socket.on('error', () => {})
  socket.on('close', () => sockets.delete(socket))
  peer = socket
})
server.listen(0, '127.0.0.1')
await once(server, 'listening')
const url = 'ws://127.0.0.1:' + server.address().port
const [command, ...args] = process.argv.slice(2)
const guest = spawn(command, [...args, url], {stdio: ['pipe', 'pipe', 'inherit']})
const exited = once(guest, 'exit')
const lines = createInterface({input: guest.stdout})[Symbol.asyncIterator]()
async function state(cmd) {
  if (cmd) guest.stdin.write(cmd + '\n')
  const line = await lines.next()
  assert.equal(line.done, false, 'expected a guest report after ' + cmd)
  return JSON.parse(line.value)
}
function frame(opcode, bytes, final = true) {
  const data = Buffer.from(bytes)
  const header = data.length < 126 ? Buffer.from([0, data.length]) : Buffer.from([0, 126, data.length >> 8, data.length & 255])
  header[0] = (final ? 128 : 0) | opcode
  return Buffer.concat([header, data])
}
let client
async function connect() {
  client = new WebSocket(url)
  await once(client, 'open')
  await state('open')
}
async function deliver(opcode, data) {
  const received = once(client, 'message')
  peer.write(frame(opcode, data.slice(0, 10), false))
  peer.write(frame(0, data.slice(10)))
  const [event] = await received
  if (opcode === 1) assert.equal(event.data, data)
  else assert.deepEqual(Buffer.from(await event.data.arrayBuffer()), Buffer.from(data))
  await state((opcode === 1 ? 'text ' : 'binary ') + data)
}
async function disconnect(clean) {
  const closed = once(client, 'close')
  if (clean) {
    peer.once('data', () => peer.end())
    peer.write(frame(8, [3, 232]))
  } else peer.destroy()
  const [event] = await closed
  assert.equal(event.wasClean, clean)
  await state('lost')
}
const watchdog = setTimeout(() => {
  console.error('websocket test timed out')
  guest.kill()
  for (const s of sockets) s.destroy()
  process.exit(1)
}, 15000)
try {
  assert.equal((await state()).opens, 1)
  await connect()
  const target = JSON.stringify({yaw: 1, pitch: -.5, emotion: 'happy', hooray: true})
  await deliver(2, target)
  await deliver(1, 'not JSON')
  await deliver(1, target.padEnd(1300))
  let s = await state('advance 10')
  assert.equal(s.torqueOn, 1)
  assert.equal(s.poses, 0)
  await deliver(1, target)
  s = await state('advance 10')
  assert.equal(s.yaw, .5)
  assert.equal(s.pitch, -.25)
  assert.equal(s.emotion, 3)
  assert.equal(s.acquires, 1)
  assert.ok(s.leadFrames >= 2646 && s.leadFrames <= 5292)
  s = await state('advance 10')
  assert.equal(s.yaw, .75)
  assert.equal(s.acquires, 1)
  assert.ok(s.leadFrames >= 2646 && s.leadFrames <= 5292)
  assert.ok(s.writes > 0)
  await disconnect(true)
  s = await state('advance 1')
  assert.equal(s.audio, 0)
  assert.equal(s.aborts, 1)
  assert.equal(s.torqueOff, 1)
  await connect()
  s = await state('advance 10')
  assert.equal(s.torqueOn, 2)
  assert.equal(s.poses, 2)
  await deliver(1, JSON.stringify({yaw: -1, pitch: 1, emotion: 1, hooray: true}))
  s = await state('advance 10')
  assert.equal(s.yaw, -.5)
  assert.equal(s.pitch, .5)
  assert.equal(s.emotion, 1)
  assert.equal(s.acquires, 2)
  // Both network transitions can happen between two guest timer events.
  await disconnect(false)
  await connect()
  s = await state('advance 10')
  assert.equal(s.torqueOff, 2)
  assert.equal(s.torqueOn, 3)
  assert.equal(s.aborts, 2)
  assert.equal(s.poses, 3)
  await deliver(1, target)
  s = await state('advance 10')
  assert.equal(s.acquires, 3)
  await disconnect(true)
  s = await state('advance 1')
  assert.equal(s.torque, 0)
  const poses = s.poses
  await state('no-servo')
  await connect()
  await deliver(1, '{"yaw":0,"pitch":0,"emotion":"S\\u0041d","hooray":true}')
  s = await state('advance 10')
  assert.equal(s.poses, poses)
  assert.equal(s.emotion, 2)
  assert.equal(s.acquires, 4)
  s = await state('stop')
  assert.equal(s.closes, 1)
  assert.equal(s.aborts, 4)
  assert.equal(s.torque, 0)
  assert.equal(s.audio, 0)
  assert.equal(s.delay, 0)
  assert.deepEqual(await state('advance 5'), s)
  guest.stdin.end('end\n')
  assert.equal((await exited)[0], 0)
  console.log('PASS actual SCMOD over loopback WebSocket: filtered pose, emotion, PCM, clean/abrupt reconnect and unload')
} finally {
  clearTimeout(watchdog)
  if (guest.exitCode === null) guest.kill()
  for (const s of sockets) s.destroy()
  server.close()
}
