import post from 'realtimeConversation/http'
import Flash from 'flash'
import Preference from 'preference'

function config() {
  const flash = new Flash('xs')
  if (flash.blockSize !== 4096 || flash.byteLength !== 0x40000) throw Error('Unexpected XS layout')
  const archive = new DataView(flash.read(0, 8))
  const offset = flash.byteLength - flash.blockSize
  if (archive.getUint32(4) !== 0x58535f41 || archive.getUint32(0) > offset) throw Error('Invalid XSA')
  const page = new DataView(flash.read(offset, 8))
  const provisioning = page.getUint32(0) === 0x44483031
  const size = page.getUint32(4)
  if (provisioning && size > 3500) throw Error('Invalid pairing')
  const raw = provisioning ? flash.readString(offset + 8, size) : Preference.get('dockHub', 'config')
  if (!raw) throw Error('Pair via USB')
  const c = JSON.parse(raw)
  if (
    !/^https:\/\/[a-z0-9.-]+(:\d{1,5})?$/.test(c.origin) ||
    !/^[!-~]{24,512}$/.test(c.token) ||
    !c.ca?.startsWith('-----BEGIN CERTIFICATE-----')
  )
    throw Error('Invalid pairing')
  if (provisioning) {
    Preference.set('dockHub', 'config', raw)
    if (Preference.get('dockHub', 'config') !== raw) throw Error('NVS write failed')
    flash.erase(offset / flash.blockSize)
  }
  return c
}

export default async function hubAnswer(sdp, active, status) {
  const c = config()
  async function send(path, token, type, body) {
    const response = await post(c.origin + '/device/v3/dock/' + path, {
      method: 'POST',
      headers: { Authorization: 'Bearer ' + token, 'Content-Type': type },
      body,
      certificate: c.ca,
      timeoutMs: 19000,
    })
    if (response.status !== 200) throw Error('Hub ' + response.status)
    return response.text()
  }
  status('Bootstrap')
  const result = JSON.parse(await send('conversation-bootstrap', c.token, 'application/json', '{"runtime":"dock"}'))
  if (!active()) return
  if (result.runtime !== 'dock' || typeof result.ticket !== 'string' || !result.ticket) throw Error('Invalid ticket')
  status('Offer')
  const answer = await send('live/sessions', result.ticket, 'application/sdp', sdp)
  if (!answer.startsWith('v=0')) throw Error('Invalid SDP')
  return answer
}
