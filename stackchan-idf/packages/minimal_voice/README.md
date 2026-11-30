# minimal_voice

通常のMODは、ホストの設定 `ai.token` と `ai.model`（省略時は `gpt-4o-mini`）を使う。マイクをミュートして会話を開始し、`Hello.` と `What did I just say?` を順番に投入する。各送信はOpenAI Responsesを使い、返答はOpenAI Speechの `tts-1`、`alloy` で読み上げる。最初の返答の再生完了を待ってから2問目を送る。両方が完了すれば5秒を上限にドレインし、途中のエラーやMOD終了時には会話を閉じる。

## 検証

通常版のビルドとテストは以下で実行できる。パスは `stackchan-idf` を基準にしている。

```sh
python tools/mod.py build packages/minimal_voice/mod.cpp -o minimal-voice.scmod
ctest --test-dir <installed-mod-build> -R minimal-voice-wasm3 --output-on-failure
```

実wasm3では既定モデルと設定モデル、トークン未設定、音声リース失敗、モデル失敗、音声合成失敗、ドレイン失敗、合成中の終了を検証する。2回目のリクエストには1回目の質問、モデルのreasoning項目、ID付きのアシスタント応答、2回目の質問が順に入る。マイク読取りや文字起こしHTTP要求が発生した場合もテストが失敗する。

### ローカルTLSで追試する

検証には試験機が信頼するCAと、リスナーのIPアドレスをSANに含むサーバー証明書を使う。CoreS3に設置する試験用MODは固定資格情報 `fixture` を使う。外部サービスに送る設定や本番用のトークンは使わない。

```sh
python tests/ai_stackchan/build_fixture.py --example minimal_voice --bind 192.168.4.30 --http-port 18542 -o fixture.scmod
python packages/minimal_voice/fixture.py --bind 192.168.4.30 --port 18542 --cert server.pem --key server-key.pem
```

リスナー起動後に試験機のホストでMODを起動する。サーバーはリクエストヘッダーと本文を検査し、Responses用のSSEと24 kHzモノラルのPCM正弦波を返す。2回の合成要求が成立すると終了する。PCのみでの追試では、リスナーの引数を `--bind 127.0.0.1 --model gpt-4o-mini` に変え、通常版MODを次のコマンドで実行する。

```sh
MINIMAL_VOICE_LOOPBACK_PORT=18542 MINIMAL_VOICE_CA=ca.pem node packages/minimal_voice/test.mjs minimal-voice.scmod
```

2026-12-01のCOM12 CoreS3試験では、認証付きHTTPSを4回送った。各返答は24,000サンプルで、合計48,000サンプルの提出に対しI²Sは48 kHzで96,000フレームを出力した。アンダーランと破棄は0。各返答の受信・再生中に18フレームずつ描画した。PCのTLSループバックでも4要求を再現し、その入出力を実wasm3で再生した。音の聞こえ方と外部OpenAIサービスの応答品質は測定していない。実機のホスト・両MOD・NVS・PHY・音声辞書は退避時の6ハッシュと一致し、会話MODの世代47に復帰した。
