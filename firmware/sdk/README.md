# CoreS3 C++ MOD SDK

展開先で Python 3.10 以降、wasm32 対応の clang++ と同じバージョンの wasm-ld を使います。Ubuntu では clang と lld をインストールします。ビルドにESP-IDFは不要です。

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o hello.scmod
```

標準はC++17です。SceneBuilder を使う場合は `--std c++20` を指定します。公開ヘッダーは `sdk/core/include/stackchan` にあります。

## 実機への導入

ESP-IDF 6.1 の Python 環境（esptool と pyserial）で、同じ配布物に含まれるホストZIPを展開せずに使います。次のコマンドは機器に書き込み、再起動します。PORT は接続先に置き換えてください。

- 空の機体の初期設定には `python3 ports/esp_idf/tools/firmware.py setup cores3-host.zip --port PORT` を使います。初期MODと辞書も書き込みます。
- 同じパーティション構成のC++ホストの更新には `python3 ports/esp_idf/tools/firmware.py update cores3-host.zip --port PORT` を使います。アプリ領域だけを更新します。
- MODの入れ替えには `python3 ports/esp_idf/tools/mod.py install hello.scmod --port PORT` を使います。

書き込みと並行してSDカードからMODを切り替えないでください。スロットの変更を検出して停止した場合は、本体を再起動してください。初期MODの設定画面ではBLE経由の設定書き込みを自動で開始しません。

Moddable 版からの直接更新は対象外です。パーティションが異なる場合は操作を中止してください。

## 会話の終了

CascadedConversation の再生を最後まで流す場合は `readReply` が0を返すまでPCMを読み、`close({CloseOptions::Mode::drain})` を呼びます。読み取り中は `SC_BUSY` が返り、読み取りを継続できます。同期ドライバーは時間制限を保証できないため、`timeoutMs` に0以外を指定すると `SC_INVALID` を返します。
