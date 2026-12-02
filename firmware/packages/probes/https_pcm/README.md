# HTTPS 音声再生中の描画と音切れを測る

CoreS3 と同じ LAN に HTTPS サーバーを置く。検証 MOD は、証明書を検証した接続から届く 3 秒の音声を再生し、描画と音声デバイスの統計を各回サーバーに返す。コマンドは `stackchan-idf` から実行する。

## 検証用音声と証明書

Windows PowerShell で、自分の LAN の IP アドレスと新しい一時ディレクトリを指定する。証明書の作成には Python の `cryptography`、付属の音声生成スクリプトには Windows の Microsoft Zira Desktop が必要。既存の 16 kHz・モノラル・16 bit PCM WAV も使用できる。

```powershell
$ip = Read-Host 'サーバーの LAN IP'
$sessionDir = Join-Path $env:TEMP ('sc-voice-' + [guid]::NewGuid())
python packages/probes/https_voice/certificates.py --directory $sessionDir --ip $ip
./packages/probes/https_voice/speech_fixture.ps1 -OutputPath "$sessionDir/voice.wav"
```

検証専用の ESP-IDF ホストの sdkconfig で `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y`、`CONFIG_MBEDTLS_CUSTOM_CERTIFICATE_BUNDLE=y` を有効にし、`CONFIG_MBEDTLS_CUSTOM_CERTIFICATE_BUNDLE_PATH` に、ビルド環境から読める `ca.pem` の絶対パスを設定する。サーバー秘密鍵 `server-key.pem` はサーバーの一時ディレクトリに置く。ホストのビルド、Wi-Fi 設定、初回書き込みは [CoreS3 用ホストの手順](../../../ports/esp_idf/README.md) に従う。

## MOD のビルドと実行

wasm32 対応 clang++ と wasm-ld がある環境でビルドする。別の開発シェルでビルドする場合も、証明書に指定した LAN IP を使う。`--compiler` と `--linker` で各ツールのパスを指定できる。

```powershell
python packages/probes/https_pcm/build.py --origin "https://${ip}:8443" -o build/packages/https-pcm.scmod
node sdk/tests/https_pcm.mjs build/packages/https-pcm.scmod
python packages/probes/https_voice/verify_server.py --bind $ip --directory $sessionDir --wav "$sessionDir/voice.wav" --trials 3 --write-bytes 3200 --output "$sessionDir/trials.jsonl"
```

サーバーが待機を始めたら、ESP-IDF 開発シェルで次を実行し、CoreS3 を再起動する。

```sh
python tools/mod.py install build/packages/https-pcm.scmod --port PORT
```

MOD は Wi-Fi 接続後に拍手を開始する。サーバーは先頭 8,000 バイトを送り、このコマンドでは続いて 100 ms ごとに 3,200 バイトずつ送る。`--write-bytes 640` では 20 ms ごとに送る。MOD は 16,000 バイト（0.5 秒分）を受信してから再生キューに渡し始める。ホストに確保するキューの上限は 750 ms・24,000 バイト。以降は受信用の 8 KiB バッファを CRC 計算と `speaker.writePacked` に共用する。リース期間中のスピーカー音量は 0.75 で、解放時に元の音量に戻る。転送の途中でサンプルの下位・上位バイトが分かれて届く場合も、順に結合する。顔の呼吸・まばたき、実際の出力レベルに応じた口の動き、拍手をホストが描画する。

3 試行の終了後は、サーバーを再起動して画面をタッチすると次の 3 試行を開始できる。Wi-Fi や検証サーバーへの接続が失敗した場合も、接続を復旧してからタッチして再試行する。

## 計測値の読み方

サーバーは 3 試行の JSON を標準出力と JSONL に書く。受信した 96,000 バイトの CRC32 はサーバー側で独立に計算した値と照合する。描画の計測区間は最初の PCM 読み出し直前から再生キューのドレイン後まで。`elapsed_us` は実機の単調時計による区間長で、`frames` は LCD に転送し終えたフレーム数。フレーム間の平均表示頻度は `(frames - 1) × 1,000,000 / (last_frame_us - first_frame_us)`、最長間隔は `max_frame_gap_us` で確認できる。

`speaker.runtime.playbackStats()` は `submitted_frames` を入力サンプルレート、`output_frames` を I²S 出力の `output_rate` で数える。再生中にバッファが空になり、音声の供給が再開した回数と最長の中断時間も返す。音量にはミキサーが I²S に渡したブロックの平均絶対振幅を使う。ピーク値は発話中に観測したブロック平均の最大値。

受信と再生が重なった間の FPS を取るには、検証用ホストで `CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y` を有効にする。シリアルログの `voice-render: overlap` に LCD 転送完了の回数、最初から最後の完了までの時間、最長間隔が出る。

実音を確かめるには、サーバーの起動引数に `--microphone Realtek --pilot` を追加し、スピーカーの音を拾えるマイク名を指定する。Python の `sounddevice` と `numpy` が必要。発話に混ぜた 2.8 kHz の検査音を 20 ms ごとに検出し、判定できなかった区間も表示する。録音はメモリ内で照合する。`--write-bytes 640` は 20 ms ごと、`--write-bytes 3200` は 100 ms ごとに同じビットレートで送る。


