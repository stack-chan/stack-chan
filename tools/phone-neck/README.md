# スマホとCoreS3の通話・首操作を試す

基点は `origin/develop` の `3ef8b7ed1f7fc4a0d5b668e4545e468d83d99f8f`。試験ごとに `git rev-parse HEAD`、Hostバイナリと設定済みMODのSHA-256、対象機種、ブラウザの版、回線を記録する。過去の人対人PoCのソースと実機ログは [prior-art.md](./prior-art.md) にある。

## 用意するもの

M5StackChan CoreS3（標準の本体内蔵ドライバー）、USBログを取るPC、マイクを使えるスマホ、両側の聞き取りを確認する二人を用意する。最初は同一LANを使う。本体のWi-Fi設定を済ませ、両端から同じ名前でアクセスできるPCにHTTPSサーバーを置く。証明書はその名前を含み、スマホが信頼するものを使う。秘密鍵はPCだけに置く。

## 通話を起動する

1. リポジトリのルートで次の環境変数を設定する。乱数はサーバーを再起動しても同じ登録を使う間は安全に保管する。利用者と本体にはそれぞれ自分のトークンだけを渡す。

   ```powershell
   $env:PHONE_NECK_HOST = '<PCのLANアドレス>'
   $env:PHONE_NECK_TLS_CERT = '<サーバー証明書チェーンのPEMファイル>'
   $env:PHONE_NECK_TLS_KEY = '<サーバー秘密鍵のPEMファイル>'
   $env:PHONE_NECK_DEVICE_TOKEN = node -p "require('node:crypto').randomBytes(32).toString('base64url')"
   $env:PHONE_NECK_CALLER_TOKEN = node -p "require('node:crypto').randomBytes(32).toString('base64url')"
   ```

2. MODにサーバー名と本体用の資格情報を渡す。プライベートCAを使う場合は次のようにCA証明書を指定する。設定済みMODにも本体用トークンが含まれるため、バイナリを共有しない。

   ```powershell
   $modDir = 'firmware/mods/examples/phone_call'
   $config = Get-Content -Raw "$modDir/manifest.local.example.json" | ConvertFrom-Json
   $config.config.phoneCall.origin = 'https://<証明書のホスト名>:8443'
   $config.config.phoneCall.deviceToken = $env:PHONE_NECK_DEVICE_TOKEN
   $config.config.phoneCall.certificate = Get-Content -Raw '<CA証明書のPEMファイル>'
   $config | ConvertTo-Json -Depth 6 | Set-Content -Encoding utf8NoBOM "$modDir/manifest.local.json"
   node tools/phone-neck/server.mjs
   ```

3. Moddable SDK 10.1.1とESP-IDF 6.1のビルド環境を有効にし、別のシェルで `firmware/` に移動する。初回はリポジトリの `npm run setup:xsl` を適用する。ビルドのみなら `npm run build` と `npm run mod:build -- mods/examples/phone_call/manifest.local.json` を実行する。対象のUSB機を確認して書き込むときは `npm run deploy`、次に `npm run mod -- mods/examples/phone_call/manifest.local.json` を使う。
4. スマホで `https://<証明書のホスト名>:8443/#token=<利用者トークン>` を開く。リンクを持つ人がこの本体に発信できる。スマホで「通話」を押し、本体に着信が表示されたまま一度待つ。この間は音声offerが届かず、本体マイクの音も届かないことを記録する。本体の着信音を確認し、頭を短くタップするか本体のメニューで「応答」を押す。着信表示と着信音が止まることを確認する。
5. 双方で相手の選んだ短い言葉を復唱する。スマホから話すと本体の口が動き、間を空けると閉じることを確認する。次に二人が同時に数字を読み、スマホで上下左右を順番に長押しする。各側で聞こえた言葉、声の欠落、エコー、動いた方向を記録する。スマホのミュート中と解除後も同じ手順で試す。本体側の声はミュート中もスマホに届くことを確認する。

## 終了・切断・再接続

首を動かしながら指を離す、スマホで終了する、本体で通話終了を選ぶ、Wi-Fiを切る、という操作を別の通話で試す。各回の最後の連番、本体の停止ログ、実際の停止を記録する。再接続後は新しい着信に本体で応答し、方向ボタンを押すまで首が動かないことを確認する。別ブラウザで無効なトークンから発信し、HTTP 401、本体での着信・動作の有無を記録する。

## 遅延と音切れを測る

| 測定対象 | 記録方法 |
| --- | --- |
| 発信から通話可能まで | スマホの発信操作と双方で確認用の音が聞こえた時点を共通時計で記録する。応答にかかった時間も分けて残す。`first-observed-duplex-rtp` はブラウザが両方向のパケットを最初に観測した時点で、聞き取りは別に記録する。 |
| 指令送信から受理まで | スマホコンソールの `command-send` とUSBの `accept` を通話ID・連番で対応づける。時刻を同期できない場合、同じ指令の `ack.roundTripMs` が受理までの上限になる。`applied=false` を受理件数から除く。片道を算出する場合は時計合わせの手順と誤差を明記する。 |
| 指令送信から首が動くまで | スマホのボタンと首を同じ計測用動画に収め、入力から最初の変位までのフレーム数と撮影fpsを記録する。送信時刻との差はスマホの入力時刻・送信ログで補正する。USBの `servo-write` はドライバーの戻り時点を表す。 |
| 指令停止 | 通信遮断の時刻、最後の受理、USBの `stop`、首が止まったフレームを記録する。タイマーの設定値と実測値は別に残す。 |
| 音切れとエコー | 両端で同時に話す区間を取り、操作していない区間と首を動かす区間で比較する。スマホの `inbound-rtp` の損失・補間サンプルの差分、本体の `audio` 統計、各人が聞いた途切れや自分の声の戻りを記録する。 |

## 外回線と方式の判定

スマホのWi-Fiを切り、CoreS3は別のWi-Fiへ接続する。両端からシグナリングに届く既存のプライベート経路を使う。スマホ用ICEサーバーは `PHONE_NECK_ICE_SERVERS` にWebRTCのRTCIceServer配列をJSONで設定する。まず `PHONE_NECK_ICE_POLICY=all` で試し、スマホの `ice-path` の選択済み候補両端を記録する。どちらかが `relay` ならTURN経由。候補種別が不明なら経路も未確認と記録する。利用可能なTURNがある場合は `PHONE_NECK_ICE_POLICY=relay` でもサーバーを再起動して新規通話で試す。回線名やポリシーの設定だけでは経路を判定できない。

首指令は既存の順序付きDataChannelを使う。同じ音声・同じ条件で、未操作時と首操作時の音質を先に測る。実機でチャネルが使えないか、操作時の音質低下を再現した場合に限り、操縦を認証済みWebSocketへ分ける比較試験に進む。

## PCだけで再実行できる試験

リポジトリのルートで実行する。ブラウザ試験にはNode 24とChrome、ChromiumまたはEdgeが必要。ブラウザを自動検出できない場合は `CHROME_PATH` を設定する。

```sh
node --test tools/phone-neck/server.test.mjs firmware/mods/examples/phone_call/mod.test.mjs firmware/mods/examples/phone_call/neck.test.mjs
node tools/phone-neck/browser-check.mjs
```

この試験の音源は模擬マイクで、両端ともPC上で動く。スマホ、実機スピーカー、マイク、サーボの合否は実機試験の欄に記録する。

## 2026-12-08の試験結果

試験コードのコミットは `720c1b9759277771ffb8c59b945f261d1ff497b5`。WSLでModdable SDK 10.1.1（`61c84af9`）、ESP-IDF 6.1（`fff9895c`）、esp-webrtc-solution（`c8650846`）を使用した。

| 試験 | 結果 |
| --- | --- |
| CoreS3向けHostと設定例MODのビルド | 成功。HostのSHA-256は `405ea836bd599076d0a5bfe76a3c7f84589edf8e63b508660c92781704918e04`。資格情報が空の設定例MODは `728d18c6c8ac918e440e7fcc74555cdb832185dab1558b9d7f34de0f8bc91b30`。 |
| シグナリング | ローカルでHTTPSの画面配信・未認証401・本体ポーリングを確認。自動試験で役割別の拒否、応答待ち、片側の途絶による失効、古い通話IDの拒否を確認。 |
| スマホ用UIとDataChannel | PCのChrome 158、模擬マイク2個、ループバックで双方向RTP、連番付き首指令と停止、ミュート操作、終了、新しい通話での古いACK拒否、ACK途絶による切断を確認。 |
| HostとMODの自動試験 | `npm run test:unit` は終了コード0。最初の987件中974件成功・13件スキップ、続く42件・6件・12件は全件成功。首の範囲と指令間隔、操作途絶、遅れて完了したトルク取得、通話ごとの明示応答も自動試験で確認。 |
| スマホとCoreS3・同一LAN | 未実施。COM6に対応するUSB機をWSLで確認。試作Host・MODの書き込み、実機USBログとスマホ統計の突合、同時発話の聞き取り、実際の首の変位・停止は未確認。 |
| モバイル回線と別Wi-Fi | 直接接続・TURN経由とも未実施。 |
| 実機での計測値 | 発信から通話可能まで、指令送信から受理・実動作まで、切断から停止までの遅延は未測定。音切れとエコーも未評価。 |

DataChannelを最初の実機候補とする。音質への影響は未判定。WebSocket比較は未実施。

## 2026-12-09の実機試験

COM6のM5StackChan CoreS3にHostと通話用の設定済みMODを書き込んだ。最初のHostはアプリ記述子のバージョンが `1` で、MODインストーラーが拒否した。リリース用ビルドで記述子を検証してから再度書き込み、USBから `xs_esp32 10.1.1+stackchan.9`、XS `17.9.3`、MODパーティション `0xfa0000` を確認した。通常ビルドにも同じ設定を適用する修正は `9ed05f9a`。実機に書いたアプリのソースは `720c1b97`。

| 実機に書き込んだもの | SHA-256 |
| --- | --- |
| リリースHost | `8e940dc13853d278a5aa3ce871b9b0d8623630537588dc4f8a27d579341d5f5f` |
| 本体用資格情報を設定したMOD | `086f9f26893c7310f9e82044f2660f574fb6348106e0e75aec1450e3d9202252` |

Hostの書き込みとMODの読み戻し照合が成功した。USBログでタッチ初期化、サーボ電源ON、アプリ起動完了を確認した。この時点では `No Wi-Fi SSID` と `network ready: skipped` が記録され、本体はオフラインだった。実機での通話・首操作・遅延・音質と外回線試験は未確認。

### 5〜10秒で終了した通話の再試験

スマホ側の操作者が、本体で応答してから数秒間、双方の声で会話できたことを確認した。旧版のサーバーログでは2回ともaccept、offer、answerが成功した。answer後の本体の最終ポーリングからそれぞれ8.104秒、8.439秒後に、終了要求がHTTP 404になった。この時間はシグナリングの記録で、実音声の継続時間は操作者による概算。

サーバーの回帰試験で、本体へのanswer配達後にスマホだけがポーリングすると、旧版の8秒の期限で通話IDが失効することを再現した。修正版 `aa35770a` はanswer配達後、本体との生存確認にDataChannelを使う。スマホが2秒ごとにpingを送り、本体が同じ通話IDでpongを返す。10秒の途絶で通話を閉じる。首指令が途絶えた場合の停止は300msのまま。

COM6に修正版MODを書き込み、実機の読み戻し照合に成功した。設定済みMODのSHA-256は `60bd7ed4c60678e0b4f8715eaa42b3e8583397994f2b794735c197e32bf2c6db`。PCのChromeで、端末役がHTTPSを停止しても20秒間にわたって両方向のRTPとpingが進み、pongを止めると通話が終了することを確認した。スマホの再試験は元の利用者リンクを新しいタブで開き、30秒の同時発話と首操作で確認する。
