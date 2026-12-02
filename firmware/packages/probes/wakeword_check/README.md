# CoreS3 の WakeNet 確認

CoreS3 の標準ホストには ESP-SR 2.4.7 の検出器と「Hi, Stack Chan」のモデルを同梱する。ビルドには Node.js が必要。モデルはアプリケーション領域に格納する。

`stackchan-idf` で `python tools/mod.py build packages/probes/wakeword_check/mod.cpp -o wakeword_check.scmod` を実行し、作成した MOD をインストールする。最初の吹き出しが表示されたら、本体に「Hi, Stack Chan」と話しかける。検出時にマイクを解放して吹き出しを更新する。画面をタップすると待ち受けに戻る。

SDK の `stackchan/wakeword.hpp` にある `voice::WakeNet` は `start`、`chunkSamples`、`detect`、`reset`、`close` を提供する。MOD 側で取得したモノラル 16 kHz の PCM16 リトルエンディアンを任意の偶数バイトに分割して渡せる。1 回あたりの上限は 8192 バイト。利用中の検出器はシステム全体で 1 個まで。MOD を閉じるとホストが検出器を解放する。

モデルと ESP-SR のライセンス通知はビルド時に固定 SHA-256 で照合し、ホストに組み込む。リリース ZIP のコメントには、そのまま読めるライセンス全文が入る。
