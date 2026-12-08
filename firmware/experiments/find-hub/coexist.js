import BLEClient from 'bleclient'
import WiFi from 'embedded:network/interface/wifi'
import Preference from 'preference'
import Timer from 'timer'

class PassiveScan extends BLEClient {
  onReady() {
    this.startScanning({ active: false, duplicates: true, interval: 0xa0, window: 0x10 })
  }

  onDiscovered() {
    this.count++
  }
}

export default function (done) {
  globalThis.startFindHubCoexistence = function () {
    delete globalThis.startFindHubCoexistence
    let scanner
    let wifi
    try {
      scanner = new PassiveScan()
      scanner.count = 0
      const SSID = Preference.get('wifi', 'ssid')
      if (SSID) {
        const password = Preference.get('wifi', 'password')
        wifi = new WiFi({
          onChanged(property) {
            if (property === 'address' && this.address) trace('[coexist] ping this address from the LAN: ' + this.address + '\n')
          },
        })
        wifi.connect(password ? { SSID, password, secure: true } : { SSID })
      } else {
        trace('[coexist] missing Wi-Fi preference; BLE scan only\n')
      }
    } catch (error) {
      trace('[coexist] setup failed: ' + error + '\n')
    }
    let intervals = 0
    const report = Timer.repeat(() => {
      trace('[coexist] received ads=' + (scanner?.count ?? 0) + ' Wi-Fi state=' + (wifi?.connection ?? 0) + '\n')
      if (++intervals === 6) {
        Timer.clear(report)
        scanner?.close()
        if (wifi) {
          wifi.disconnect()
          wifi.close()
        }
        trace('[coexist] finished\n')
      }
    }, 10000)
  }
  done?.()
}
