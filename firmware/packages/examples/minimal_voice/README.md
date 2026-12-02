# minimal_voice

通常のMODは、ホストの設定 `ai.token` と `ai.model`（省略時は `gpt-4o-mini`）を使う。マイクをミュートして会話を開始し、`Hello.` と `What did I just say?` を順番に投入する。各送信はOpenAI Responsesを使い、返答はOpenAI Speechの `tts-1`、`alloy` で読み上げる。最初の返答の再生完了を待ってから2問目を送る。両方が完了すれば5秒を上限にドレインし、途中のエラーやMOD終了時には会話を閉じる。

## 検証

通常版のビルドとテストは以下で実行できる。パスは `stackchan-idf` を基準にしている。

```sh
python tools/mod.py build packages/examples/minimal_voice/mod.cpp -o minimal-voice.scmod
ctest --test-dir <installed-mod-build> -R minimal-voice-wasm3 --output-on-failure
```

実wasm3では既定モデルと設定モデル、トークン未設定、音声リース失敗、モデル失敗、音声合成失敗、ドレイン失敗、合成中の終了を検証する。2回目のリクエストには1回目の質問、モデルのreasoning項目、ID付きのアシスタント応答、2回目の質問が順に入る。マイク読取りや文字起こしHTTP要求が発生した場合もテストが失敗する。

### ローカルTLSで追試する

検証には試験機が信頼するCAと、リスナーのIPアドレスをSANに含むサーバー証明書を使う。CoreS3に設置する試験用MODは固定資格情報 `fixture` を使う。外部サービスに送る設定や本番用のトークンは使わない。

```sh
python tests/ai_stackchan/build_fixture.py --example minimal_voice --bind 192.168.4.30 --http-port 18542 -o fixture.scmod
python packages/examples/minimal_voice/fixture.py --bind 192.168.4.30 --port 18542 --cert server.pem --key server-key.pem
```

リスナー起動後に試験機のホストでMODを起動する。サーバーはリクエストヘッダーと本文を検査し、Responses用のSSEと24 kHzモノラルのPCM正弦波を返す。2回の合成要求が成立すると終了する。PCのみでの追試では、リスナーの引数を `--bind 127.0.0.1 --model gpt-4o-mini` に変え、通常版MODを次のコマンドで実行する。

```sh
MINIMAL_VOICE_LOOPBACK_PORT=18542 MINIMAL_VOICE_CA=ca.pem node packages/examples/minimal_voice/test.mjs minimal-voice.scmod
```

2026-12-01のCOM12 CoreS3試験では、認証付きHTTPSを4回送った。各返答は24,000サンプルで、合計48,000サンプルの提出に対しI²Sは48 kHzで96,000フレームを出力した。アンダーランと破棄は0。各返答の受信・再生中に18フレームずつ描画した。PCのTLSループバックでも4要求を再現し、その入出力を実wasm3で再生した。音の聞こえ方と外部OpenAIサービスの応答品質は測定していない。実機のホスト・両MOD・NVS・PHY・音声辞書は退避時の6ハッシュと一致し、会話MODの世代47に復帰した。

### PC の通常版 WASM で実サービス経路を試す

`stackchan-idf` から通常版をビルドする。ビルドと次の2つの回帰試験にはキーもネット接続も不要。

```sh
python tools/mod.py build packages/examples/minimal_voice/mod.cpp -o minimal-voice.scmod
node packages/examples/minimal_voice/test.mjs minimal-voice.scmod
node packages/examples/minimal_voice/service-mock.mjs minimal-voice.scmod
```

実サービスを担当する人だけが、ビルド後、診断オプションを外した Node.js プロセスに秘密管理ツール等から `OPENAI_API_KEY` を注入し、次を1回だけ起動する。キーをコマンド行に書かない。起動し直すと新しい有料試験になる。失敗時も送信済みの要求には課金される可能性がある。

```sh
node packages/examples/minimal_voice/service-smoke.mjs --live-once minimal-voice.scmod
```

PC ホストは通常版 MOD にダミーの資格情報を渡す。実際のキーは送信時にだけメモリ上で置換し、ゲスト要求の宛先・本文・順序を検査してから、証明書とホスト名を検証する HTTPS で api.openai.com に送る。リダイレクトと再試行は行わない。Responses は gpt-4o-mini、store=false、最大64出力トークン、SSE 最大256 KiB。Speech は tts-1 / alloy、入力最大512バイト、PCM 最大512 KiB。各 HTTP 要求は20秒、4要求で合計60秒の予算を共有する。本文・音声・キーをファイルやログへ保存しない。

合格には次のすべてが必要。

- 固定英文2問を順に送り、Responses → Speech → ドレインを2回完了する。2問目には1問目とその実際の応答履歴を含める。
- 完了イベントから得た各返答をそのまま合成する。2問目は大文字小文字を問わず単語 `hello` を含むことを確認する。言い換えは失敗し得る。意味の正しさ全般を採点する試験ではない。
- 空でない偶数長の PCM を、各ターンとも受信した全バイトと一致する形で 24 kHz の PC 側スピーカー代替へ渡し、音声リースを解放する。成功時の出力は要求数・ドレイン数・ターン別サンプル数。

通常版での今回の実測は既存オフライン8ケースと mock 12ケース。mock の正常系では各ターン 2,400 / 3,001 サンプルを受理した。各要求位置での失敗、不正な完了応答・PCM、2問目の誤答では後続要求を停止した。実 API 経由の MOD 動作、課金額、発話の聞こえ方は今回未測定。
