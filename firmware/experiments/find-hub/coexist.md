# CoreS3 radio coexistence probe

From firmware/, build the opt-in image with:

    npm run build:m5stackchan_cores3 -- --manifest=experiments/find-hub/coexist-manifest.json

Use the same manifest with the sample's deployment command. For an approved
model, the local credential overlay must include coexist-manifest.json.
This profile starts a 60-second passive BLE scan and joins the Wi-Fi network
already saved in the standard host preferences when the accessory radio is
first enabled. Each 10-second serial sample contains a cumulative BLE packet
count and the Wi-Fi state. It does not retain discovered addresses or names.

1. Place one known advertising device nearby, tap Enable radio and record
   the serial log. The scanner listens for 10 ms every 100 ms.
2. From NucBox on the same LAN, run
   `ping -n 15 <IPv4-address-from-the-serial-log>` on Windows.
3. During those pings, run
   `python experiments/find-hub/inspect_gatt.py <current-accessory-BLE-address>`.
4. Record the ping replies, GATT result and increase in advertisement counts
   over overlapping time intervals. Zero callbacks could also mean no nearby
   advertisers. An IP assignment alone does not demonstrate data transfer.

The stock Stack-chan settings service is a separate BLEServer subclass
(PreferenceServer in host/modules/connectivity/preference-server.ts). The
SDK's NimBLE backend permits only one server instance; the settings service
also advertises its UART service and a device name on disconnect. Starting it
beside the tracker as a second server will fail. Testing this service
simultaneously requires a shared server and an explicit settings window in a
future host integration. This profile exercises one peripheral and one
central and does not expose the UART settings service.

The generated ESP32-S3 recipe included the diagnostic and both GATT service
files. Its SDK configuration enabled both central and peripheral roles.
NimBLE builds passive discovery when either central or observer is enabled.
Hardware results for this profile are pending. Report a local GATT smoke test
and a test with provisioned, rotating Find Hub advertising separately.
