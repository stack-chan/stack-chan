# Windows の日本語音声で話す C++ MOD

この MOD は、朝の散歩についての日本語の文章を起動時に Windows に送り、Microsoft Haruka Desktop がそのリクエストで合成した音声を CoreS3 で再生する。画面では拍手と顔のアニメーションが続く。文章は [mod.cpp](mod.cpp) の `passage` で変更できる。

## ビルドと実行

同じ LAN 上の Windows PC に Microsoft Haruka Desktop 日本語音声を用意する。[検証用証明書とホストの手順](../https_pcm/README.md) に従って専用 CA を生成し、その CA を組み込んだ CoreS3 ホストで Wi-Fi に接続する。コマンドは `stackchan-idf` から実行する。

```powershell
$ip = Read-Host '証明書に指定した Windows PC の LAN IP'
$sessionDir = Read-Host 'ca.pem とサーバー証明書を置いたディレクトリ'
python packages/probes/https_pcm/build.py --source packages/probes/windows_tts/mod.cpp --origin "https://${ip}:8443" -o build/packages/windows-tts.scmod
node sdk/tests/https_pcm.mjs build/packages/windows-tts.scmod --tts
python packages/probes/live_tts/server.py --bind $ip --directory $sessionDir --modes clean --output "$sessionDir/live-speech.jsonl"
```

サーバーが待機を始めたら、ESP-IDF の開発シェルから `python tools/mod.py install build/packages/windows-tts.scmod --port PORT` を実行し、CoreS3 を再起動する。終了後は、サーバーを起動し直して画面にタッチすると同じ文章をもう一度読み上げる。3 回の比較計測には `--modes clean,pilot,pilot` を指定する。後の 2 回はサーバーが音声に測定信号を重ねる。マイクを使った音響照合はサーバー側で、たとえば `--microphone Realtek` のように入力装置名を指定して有効にする。サーバー単体の TLS・音響解析テストは `python packages/probes/live_tts/test_loopback.py --test-analysis` で実行できる（`cryptography` と `numpy` が必要）。

## MOD から TTS を使う

[WindowsTts](../../../sdk/providers/include/stackchan/windows_tts.hpp) は `voice::TTS` を実装する。MOD は `open` でセッションを作り、`write` に UTF-8 の文章を渡す。`endInput` が保留中の文章を `POST /synthesize` に送る。複数区間を順に扱う場合は `flush` の後でその区間の出力を読み切ってから次の文章を書く。セッションあたり一度に蓄積できる文章は 3,000 バイト。音声名は空、`default`、`Microsoft Haruka Desktop` を受け付ける。

サーバーは一つの HTTPS レスポンスから 16 kHz・モノラル・s16le の PCM を返す。`session.output().read` は読み出したサンプル数を返し、区間の終了は 0 で伝える。途中で発話を終了する際は `session.close()` で通信を閉じる。

この MOD は受信した音声から 0.5 秒分を確保して再生を開始する。0.5 秒未満の発話は終端まで受信してから再生する。ホスト側のキュー上限は 0.75 秒分で、ゲストは発話時間に依存しない固定サイズのバッファを使う。1 回の発話の上限は 120 秒。再生キューをドレインし終えたら `POST /report` で実際に受信したバイト数と CRC32、描画時刻、音声統計を返す。描画・アンダーランの単位と集計方法は [計測値の読み方](../https_pcm/README.md#計測値の読み方) を参照。

