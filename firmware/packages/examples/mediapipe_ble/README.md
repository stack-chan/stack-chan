# BLE で顔と手を動かす MOD

`mediapipe_ble` は Nordic UART Service を使い、原版の Web Bluetooth クライアントから LocalPeer の `tracking.update` を受け取る。相対座標の手、目の開き、口を含む v4 のほか、v1 のオブジェクトと v2・v3 の配列を扱う。最後の有効な更新から1秒経つと、手を消して顔を中立に戻し、トルクを解放する。[送信側の実装](../../../../web/mediapipe/tracking.mjs)

`cheerup_ble_lite` は別の GATT サービス `450f932b-bb09-4fe3-9856-6f66ddcc43ec` を広告する。書き込み特性 `a2abc192-26aa-45d9-aa17-42db27585c57` に `{"yaw":0,"pitch":0,"emotion":"happy","hooray":true}` を送ると、顔と姿勢を更新し、歓声を再生する。再生後に `hooray` を false、true の順に送ると次の歓声を再生できる。[WebSocket 版と共通の録音](../cheerup_ws/README.md)

## 検証

COM6 の CoreS3 と Windows の実 BLE アダプターで、両方の配布用 MOD を交換して確認した。STK の混在ケースの `HaPpY` を端末が受信して LCD 表情が変わった。歓声の3回の出力は 48 kHz で 41,796、41,796、30,094 サンプル、アンダーランはすべて0。修正前は1回につき20 ms分だけ PCM を補給しており、同じ38,400入力サンプルで11回のアンダーランがあった。修正版はミキサーの出力位置から80 ms先まで補給する。

MediaPipe の試験では PC が原版形式の追跡値を20バイトずつ書き、機体の HELLO 通知、笑顔と開口、手の位置を確認した。LCD 転送直前の座標 (236, 45) は `0000` → `ffff` → `0000` と変わり、最後の入力から1秒経つと顔、口、手が元に戻った。追跡値は固定データで、PC カメラの検出精度とサーボの実角はこの試験の対象外。

Linux の `tests/installed_mod` CTest で `cheerup-ble` と `mediapipe-ble` を選ぶと、両方の配布用 MOD を wasm3 で実行する。歓声のビルドには WAV を `#embed` で取り込める wasm32 向け Clang が必要になる。[通信レコードの相互運用テスト](../../../ports/esp_idf/components/local_peer/tests/ble_compat.mjs)

Windows では Python に Bleak、pyserial、esptool を用意し、CoreS3 の USB ポートと PC の BLE アダプターを使う。診断ホストは `CONFIG_STACKCHAN_SERVO_DRIVER="none"`、`CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`、`CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y` でビルドする。テストは CoreS3 の USB 側で読んだチップアドレスと GATT サービスから接続先を決める。ポート、ホストイメージ、同じビルドの sdkconfig と partition-table、試験前の選択スロットと MOD、両ゲストを指定して実行する。テスト後は退避した6領域を照合し、元の MOD の起動を確認する。[実機試験の引数と合格条件](../../../ports/esp_idf/tests/hil/ble_pose_cores3.py)
