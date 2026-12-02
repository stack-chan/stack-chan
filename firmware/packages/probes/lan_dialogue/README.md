# CoreS3 のマイクで Windows と日本語で会話する

起動時にマイクが開く。話し終えると、MOD が音声を同じ LAN にある Windows の日本語音声認識サービスに送る。聞き取った文章と直近 3 往復の履歴をローカル LLM に渡し、その返事を Microsoft Haruka Desktop で合成して CoreS3 のスピーカーから流す。再生中は拍手・呼吸・まばたき・口の動きを描画する。返事の再生が完了したらすぐに次の入力へ移り、最初のマイクブロックから発話を検出する。約 30 秒間音声入力がないと待機に入り、画面へのタッチで再開する。音声認識が失敗したり空の結果を返したりした場合や、LLM・音声合成との通信に失敗した場合は、新しい発話を待ち直す。これらの失敗が 3 回連続すると待機に入り、タッチで再開できる。

顔画面をタップすると上端に AppBar が現れる。右上のアプリボタンから「会話情報」を開くと、起動してから返答を最後まで再生した会話の回数を表示する。左上の「戻る」で顔画面に戻る。メニューボタンから DrawerMenu の「会話を開始」を選ぶと、待機中のマイクを再開できる。

同じアプリ一覧から「ｽﾀｯｸﾁｬﾝ JUMP」も開ける。ゲーム画面をタップして障害物を飛び越える。衝突したら、もう一度タップすると最初から遊べる。ゲームを開くと進行中の会話処理を停止する。会話中にゲームを開いた場合は「戻る」でマイクの待受を再開する。

## ビルドと実行

[専用 CA を組み込んだホストの手順](../https_pcm/README.md) に従って CoreS3 を Wi-Fi に接続する。Windows に Microsoft Haruka Desktop、LM Studio と会話モデルを用意する。標準の音声認識は sherpa-onnx と ReazonSpeech k2-v2 を使う。ランチャーは `%LOCALAPPDATA%/stackchan-dialogue` 配下の `sherpa`、`models/reazonspeech-k2`、`tls` を読む。次の例は `stackchan-idf` ディレクトリから実行する。

新しい PC に会話サービスを用意するときは、Python の `cryptography` を入れ、次のコマンドで専用の証明書を一度発行する。ホストをビルドする際の `CONFIG_MBEDTLS_CUSTOM_CERTIFICATE_BUNDLE_PATH` には、このディレクトリの公開証明書 `ca.pem` を指定する。サーバーの秘密鍵は Windows のユーザーディレクトリに保管する。

```powershell
$ip = Read-Host 'Windows の LAN IP'
$tls = Join-Path $env:LOCALAPPDATA 'stackchan-dialogue/tls'
python packages/probes/https_voice/certificates.py --directory $tls --ip $ip --valid-days 730
```

```powershell
python packages/probes/lan_dialogue/prepare_reazonspeech.py
lms get https://huggingface.co/lmstudio-community/Qwen3-4B-Instruct-2507-GGUF@q4_k_m --gguf -y
$ip = Read-Host '証明書の Windows LAN IP'
python packages/probes/https_pcm/build.py --source packages/probes/lan_dialogue/mod.cpp --origin "https://${ip}:8443" -o build/packages/lan-dialogue.scmod
./packages/probes/lan_dialogue/start-windows-provider.ps1 -BindAddress $ip
```

ESP-IDF の開発シェルで `python tools/mod.py install build/packages/lan-dialogue.scmod --port PORT` を実行し、CoreS3 を再起動する。コンソールに `dialogue: capture_primed` が出たら話しかける。ゲートウェイの標準出力には各段階の計測値が出る。`-ShowText` を指定すると認識文と返事も表示する。whisper.cpp を使う場合は `-Recognizer whisper` を付ける。個別に構成したサービスは `windows_provider.py --help` の `--reazonspeech`、`--stt`、`--llm` で指定できる。

ランチャーは LM Studio に登録されたモデル名 `qwen3-4b-instruct-2507` を使う。検証機の Radeon では推論プロセスが異常終了したため、起動時も再読み込み時も `lms load --gpu off` で CPU に読み込む。保持時間の上限は設定しない。応答前にも読み込み状態を確かめるため、LM Studio がモデルを解放していても次の依頼で復帰する。`GET /health` はこのモデルが読み込まれているときに HTTP 200、読み込まれていないときに HTTP 503 を返す。

## 一往復の流れと計測

MOD が `ConversationPipeline` で音声リースを取得し、`CascadedConversation` に STT、会話エージェント、TTS を注入する。マイクは 16 kHz・モノラルの 80 ms ブロックを読み取る。起動時だけ最初の 240 ms で背景音を測り、その後は各 10 ms の区間で背景音に対する振幅を判定し、発話直前の 80 ms も取り込む。100 ms 未満の単発音は音声リースを保ったまま捨てる。400 ms の無音、または録音上限の 8 秒で入力を終了する。長い発話の PCM は録音を止めた後で分割して送る。STT の確定結果を `pipeline.submit` に渡し、返事の PCM を分割して再生する。音声リースをドレインしてから発話の完了を確認し、その一往復を履歴に加える。

各往復の計測値は再生終了時に保存する。次の発話の録音が終わった後、または約 30 秒の無音で待機に入るときに `POST /dialogue-report` で送る。時刻はすべて実機の単調時計で計測する。最後に声があった 10 ms 区間の末尾から、最初に非ゼロの音声を含むブロックが I²S に受理された時刻までが応答時間。発話終了判定、STT 完了、LLM 完了、TTS ストリーム開始も同じ時計で記録する。返事中の FPS は連続する表示完了時刻から `(reply_frames - 1) * 1e6 / (reply_last_frame_us - reply_first_frame_us)` で求める。マイクブロックの実測平均間隔は `capture_span_us / (capture_blocks - 1)`、最大間隔は `capture_max_gap_us` で確認できる。I²S の受理時刻と物理スピーカーから音が出る時刻の間にはデバイスの出力遅延がある。

COM12 での3往復について、[応答時間、返答中の描画性能、外部マイクによる音切れの測定結果](../../../ports/esp_idf/docs/porting/cascaded-conversation-cores3.md)を記録した。

## 実機を使わない回帰テスト

`python prepare.py` を実行した環境で、パッケージを製品と同じ wasm3 と命令予算で実行する。テストは長い STT 入力の分割送信、返事の直後に始まる 160 ms の発話、空の認識・切断からの復帰、連続失敗の上限、2 往復目の履歴、再生 PCM のバイト列、応答時間レポート、終了時のリース解放を検査する。

```sh
cmake -S packages/probes/lan_dialogue/tests -B build/dialogue-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/dialogue-tests
build/dialogue-tests/dialogue_guest build/packages/lan-dialogue.scmod
```

6 往復の試験では 3 往復分の履歴を使い切り、古い発話が順に外れることを確認する。全無音の試験では wasm3 のオペランドスタックを 1,664 バイトに制限し、30 秒の無音後にマイクのリースを解放できることを確認する。通常の会話試験と実機は 16 KiB の設定で動作する。





