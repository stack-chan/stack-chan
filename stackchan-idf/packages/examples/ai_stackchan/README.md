# 押して話す AI ｽﾀｯｸﾁｬﾝ

標準の顔画面で「押して話す」を押している間、マイクで音声を受け取ります。物理 A ボタンがある機種では A ボタンを使います。指を離すと Whisper で文字にし、Responses API に会話履歴を渡し、返答を日本語で読み上げます。押し直すと進行中のターンを中断します。Drawer の「会話を終了」で音声リースを解放し、履歴を消去します。

通常の MOD は `stackchan-idf` ディレクトリでビルドします。

```sh
python3 tools/mod.py build packages/examples/ai_stackchan/mod.cpp -o build/packages/ai-stackchan.scmod
```

Wi-Fi と文字列設定 `ai.token` を使います。`ai.model` の既定は `gpt-4o-mini`、`ai.voice` は `alloy` です。モデルは `set_emotion` で表情を変更できます。カメラ搭載機では `observe` で 176×144 の JPEG を同じモデルに渡し、画像についての回答と撮影時刻を会話に戻せます。`tts.type` が `sanotts` の場合、このホストはローカルの Stack-chan Voice で読み上げます。

## CoreS3 の再現試験

PC と端末を同じ LAN に接続します。検証用ホストには USB タッチコンソール、再生描画トレースとテスト用 CA が必要です。[音声再生試験の手順](../../probes/https_pcm/README.md) に従って LAN IP を含む証明書を用意し、ホストの証明書バンドルに公開 CA を追加します。

```sh
python3 tests/ai_stackchan/build_fixture.py --bind "$LAN_IP" -o build/packages/ptt-fixture.scmod
python3 tools/mod.py install build/packages/ptt-fixture.scmod --port "$DEVICE"
python3 tests/ai_stackchan/cores3.py --port "$DEVICE" --bind "$LAN_IP" --certificates "$CERT_DIR"
```

試験 MOD は PC の HTTPS サーバーに接続します。サーバーは実機マイクの WAV とカメラの JPEG をメモリ内で検査し、決まった文字起こし、ツール呼び出し、24 kHz の検査音を返します。2 往復後に Drawer で終了し、スピーカーに渡したサンプル数、I²S 出力、アンダーランを照合します。外部サービスの認識精度や音声の自然さを評価する場合は、通常の MOD を使います。
