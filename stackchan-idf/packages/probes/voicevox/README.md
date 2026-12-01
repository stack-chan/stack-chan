# VOICEVOX MOD

画面をタップすると、LAN 上の VOICEVOX ENGINE に日本語を送り、CoreS3 のスピーカーで読み上げます。スタイル ID はエンジンの `/speakers` で確認できます。MOD は `/audio_query` の応答をそのまま `/synthesis` に渡し、返された 24 kHz・モノラルの 16-bit PCM WAV を読みながら再生します。[VOICEVOX ENGINE の HTTP 合成例](https://github.com/VOICEVOX/voicevox_engine#http-リクエストで音声合成するサンプルコード)

`stackchan-idf` ディレクトリで、アドレスを自分のエンジンに置き換えてビルドします。

```sh
python packages/probes/voicevox/build.py --engine http://192.168.1.10:50021 --style 1 --text "こんにちは" -o build/packages/probes/voicevox.scmod
```

既存 MOD から使う場合は `stackchan/voicevox.hpp` を include し、`VoicevoxTTS` を静的ストレージに置きます。プロバイダは同時に一つのセッションを扱います。`write` で UTF-8 テキストを追加し、`flush` でその区間の合成を開始します。`output().read` が 0 を返すまで PCM を読み取ると、次の区間を書けます。最後の区間は `endInput` で開始でき、出力を読み終えたら `close` で解放します。サンプルはタイマーのコールバックごとに最大 1,024 サンプルを取り出します。

1 区間の入力上限は 1,024 バイト、URL はエスケープ後に 2,048 バイト、エンジンが生成した合成クエリは 16 KiB です。長文は複数の区間に分けます。

## 検証

次のコマンドは既定のスタイルと例文でビルドしたパッケージを使います。ローカルの HTTP サーバーが分割された WAV を返し、Node が実際の MOD の再生サンプルを照合します。最後の引数に指定する wasm3 テストは、本番の MOD ランタイムのイベント予算で長い WAV を再生します。

```sh
python packages/probes/voicevox/build.py --engine http://voicevox.local:50021 -o build/packages/probes/voicevox.scmod
cmake -S packages/probes/voicevox/tests -B build/voicevox-tests -G Ninja
cmake --build build/voicevox-tests --target voicevox_gas
python packages/probes/voicevox/tests/run.py build/packages/probes/voicevox.scmod build/voicevox-tests/voicevox_gas
```
