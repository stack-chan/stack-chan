# XiaoZhi v1 音声経路

`voice_path_check` の `xiaozhi` は、元例と同じ `voicePathCheck.xiaozhi` 設定を使う。必要な値は `endpoint`、`deviceId`、`clientId`。任意で `accessToken`、`listeningMode`、`features`、`helloExtension`、`mcp.serverInfo` を指定できる。ビルド時の設定はMODに含まれる。

Drawer の **Start test** で接続し、サーバーのhello後に録音を開始する。サーバーのTTS開始でマイクを止め、受信したOpusを再生する。応答末尾の無音フレームまで再生した後に録音を再開する。**Stop test** または `maxMs` で接続と音声リースを閉じる。この経路の録音はサーバー駆動で、元例は「Record / Send」ボタンにPTTを割り当てていない。会話の音量は `volume` に従う。

上り音声は16 kHzモノラル、60 ms、DTX/VBR有効のOpus。下りはserver helloの `audio_params` に従う。省略時は24 kHzモノラル、60 ms。XiaoZhi専用のヘッダー検査を使う。TLSなしでBearerを使う場合はlocalhostまたはプライベート/リンクローカルIPv4に限り、URI内の資格情報やヘッダー改行は拒否する。通常のWebSocket workerのヘッダー規則はそのまま適用される。

### 実機試験

ホストと独立したLinuxのlibopusで上りを復号し、下りのテスト音を符号化する。実マイクから受け取ったパケットはメモリ上で解析し、サンプル数とピークのみ出力する。対向にはPythonの `websockets` パッケージが必要。下記のパスは `firmware/ports/esp_idf` を基準にしている。

```sh
ctest --test-dir <installed-mod-build> -R xiaozhi-wasm3 --output-on-failure
python ../../packages/examples/voice_path_check/build.py tests/xiaozhi/fixture.json -o xiaozhi.scmod
python tests/xiaozhi/fixture.py --bind 192.168.4.30 --port 18560
```

fixture.json内のIPとポートを試験用PCに合わせる。Windowsでは `--wsl-oracle` にOpenClaw WSL上のopus_oracle.pyの絶対パスを指定する。上記MODを設置した機体で **Start test** を押し、対向に `resumed listening` が表示されたら **Stop test** を押す。追試には実サービスの資格情報を使用しない。

2026-12-01のCoreS3（COM12、首サーボ無効）では、固定試験資格情報でのWebSocketハンドシェイク、MCP tools/list、異なるsession IDの無視、ストリーム再開、切断を確認した。PC側で上り6パケットを5,760サンプルに復号した（16 kHz、ピーク590）。下り12パケットのうち6つをWebSocketの複数フレームに分割した。実機は24 kHzで18,720サンプルを提出し、I²Sは48 kHzで37,440フレームを出力した。提出数には元実装と同じ末尾60 msの無音を含む。アンダーランと破棄は0。音響品質の聴感評価と外部XiaoZhiサービスへの接続は実施していない。factory、両MOD、NVS、PHY、音声辞書を試験直前のハッシュに照合し、会話MOD世代47の起動を確認した。

この例は追加ツールを登録しないため、MCPの公開ツール一覧は空。元例に購読者がない字幕・感情・glyph push・system/customイベントは表示しない。
