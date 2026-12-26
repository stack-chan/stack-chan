# Stack-chan の ESP-IDF ホストと C++ MOD

[担当別の残件と受け入れ条件](docs/porting/remaining-tasks.md)・[実機移植台帳](docs/porting/port-status.md)・[42件の example 対応表](docs/porting/example-ports.md)

CoreS3 用のホストが LCD、タッチ、音声デバイス、Wi-Fi を所有する。MOD は C++ ソースを wasm32 にコンパイルし、単独の `.scmod` ファイルとして配布する。ホストはフラッシュ上の MOD を wasm3 で実行する。利用者はホストのビルド環境を用意せずに、ESP-IDF のパーティション書き込みツールで MOD を交換できる。

ESP-IDF、Linux、Moddableで実装を共有する方針と、機能ごとの検証順は[共通コアとターゲットの移植設計](architecture.md)にまとめた。

[3D顔の操作、従来表示への切り替え、PCでの再生](docs/avatar3d.md)

## CoreS3 用ホストをビルドする

ESP-IDF 5.5 系の開発シェルで、このディレクトリから実行する。

```sh
python prepare.py
idf.py build
```

初回の `prepare.py` は ShapoGFX、LovyanHAL v2、wasm3、ESP WebRTC、dr_libs、tl::expected を固定リビジョンで取得する。CoreS3 のボード制御、サーボ通信、フォルマント音声合成はこのリポジトリに含まれる。以前の環境から切り替える場合は `python prepare.py` の後に `idf.py reconfigure` を実行し、古いコンポーネントの参照を更新する。

ShapoGFX が顔とウィジェットを描画し、LovyanHAL の [CoreS3 ボード実装](components/board/cores3.cpp) が LCD とタッチを初期化する。[LCD 転送](docs/avatar3d.md) と SD カードは SPI2 を共有する。電源、センサー、音声コーデックは共通の I²C バスを使い、音声の入出力は LovyanHAL の I²S を使う。

`prepare.py` は LovyanHAL の CoreS3 に[バス共有用の変更](components/board/cores3-shared-buses.patch)を適用する。GC0308 のカメラドライバーと LovyanHAL が同じ I²C コントローラーを借り、起動時は SD カードを SPI モードに切り替えるコマンドを LCD の初期化前に送る。

`prepare.py` は wasm3 に実行用パッチを適用する。Xtensa では wasm3 が連続する命令を4個ずつ実行してループへ戻るため、長い関数でも直列の命令数に比例してネイティブスタックが増えない。関数の呼び出しには16 KiBの上限を適用する。ホストの出力は `build/stack-chan-host.bin`。

WebRTC 有効時は、音声の入出力と TLS 通信に必要な内部 RAM を確保するため、512 バイトを超える通常のメモリ割り当てでは PSRAM を優先する。この設定は同じホスト上のすべての MOD に適用される。既存の `sdkconfig` を使う場合は、`idf.py menuconfig` で `SPIRAM_MALLOC_ALWAYSINTERNAL` を検索して `512` に設定し、ホストを再ビルドする。

## 初回セットアップとホスト更新

配布 ZIP にブートローダー、パーティション表、ホスト、音声辞書、標準 MOD を同梱する。ボードや描画ライブラリのライセンスは ZIP のコメントに含める。標準 MOD はほかの MOD と同じ SDK とビルドコマンドで作成する。

```sh
python tools/mod.py build ../../packages/default_behavior/mod.cpp -o build/packages/default-behavior.scmod
python tools/firmware.py package --build-dir build --default-mod build/packages/default-behavior.scmod -o build/stackchan-cores3.zip
```

初回は ESP-IDF の Python 環境で次を実行する。`setup` は空のスロット A に世代 1 の標準 MOD を書き込み、読み戻して照合する。

```sh
python tools/firmware.py setup build/stackchan-cores3.zip --port PORT
```

同じパーティション構成の機体に新しいホストを配るときは `update` を使う。書き込み先は `factory` のみで、利用者の MOD・Wi-Fi 設定・音声辞書を引き継ぐ。

```sh
python tools/firmware.py update build/stackchan-cores3.zip --port PORT
```

Wi-Fi は保存済みの `stackchan_cfg/wifi_ssid` と `wifi_pass`、次に Moddable 版の `wifi/ssid` と `password` を読む。初回設定には `idf.py menuconfig` の「Stack-chan Wi-Fi」も使える。この方法で設定した認証情報はホストのバイナリに含まれる。

## MOD を単独で作成・交換する

ビルドには wasm32 対応の clang++ と wasm-ld を使う。`--compiler` でコンパイラのパスを指定できる。

```sh
python tools/mod.py build ../../packages/examples/hand_props/mod.cpp -o build/packages/examples/hand_props.scmod
python tools/mod.py build ../../packages/probes/voice_echo/mod.cpp -o build/packages/probes/voice_echo.scmod
python tools/mod.py install build/packages/probes/voice_echo.scmod --port PORT
```

インストーラは接続先のパーティション表から `mod_a` と `mod_b` を探す。両方に有効なパッケージがある場合は本体を再起動し、初期化が完了したスロットの反対側に書き込む。起動時は新しい世代から順に CRC・ABI・初期化を確認する。成功したスロットと世代は `mod-boot: ready`、両方が使えない場合は `mod-boot: recovery` と表示される。復旧には通常と同じ `tools/mod.py install` を使う。

`hand_props` は画面から指を離すたびに小物を切り替える。`voice_echo` は MOD 自身が会話プロバイダを実装し、タッチをきっかけに録音と再生を行う。音声データはデバイス内で扱う。

## MOD の画面とアニメーション

[drawer_screen](../../packages/examples/drawer_screen/mod.cpp) は Drawer にボタンを登録し、`ctx.ui.setMain` で画面を開く。画面ハンドルからコンテナ、ラベル、ボタンを作成し、親ハンドルで階層を指定する。タップは画面の `onTap` に届く。`screen.schedule` で登録したタイマーと子ウィジェットはその画面の寿命に従い、画面を閉じると `onClose` が呼ばれる。

Drawer に選択肢や色見本を置くには、各選択肢の値・表示名と初期値を `DrawerChoices<N>` に入れ、`ctx.ui.addDrawerItem` で登録する。選択すると MOD の `onDrawerSelection` にアクション ID と選んだ値が届く。「戻る」で選択を取り消した場合は呼ばれない。トグルは `onDrawerAction` で操作を受け取り、MOD が状態を変更した時点で `ctx.ui.setDrawerButtonState` を呼ぶと表示に反映される。[通常の SDK だけで登録する例](tests/drawer_kinds/mod.cpp)

AppBar の下に開く画面の描画領域は 320×196。設定のように LCD 全体を使う場合は、最初に `screen.screenBackground(color)` を呼ぶと、描画とタッチの原点が LCD 左上になり、320×240 を使用できる。

`screen.actionButton(parent, bounds)` は半径6 pxの角丸ボタンを作る。押下中は背景色が変わり、指が開始位置から縦か横に8 pxを超えて動くとタップが取り消される。`screen.slider(parent, bounds, percent)` はドラッグに追従し、`onSlide` で途中の値と指を離したときの値を区別できる。音量設定では途中の値を表示し、指を離したときに確定する。[音量設定の実装](../../packages/default_behavior/volume_settings.hpp)

[timeline_motion](../../packages/probes/timeline_motion/mod.cpp) は `screen.createTimeline(20)` で Timeline を作り、`bindX` で矩形と結び付け、`to(252, 180, TimelineCurve::quadEaseOut)` で滑らかに移動する。再生中の `to` は表示中の値から開始する。複数区間を組み合わせる場合は `play` に [TimelineStep](../../sdk/core/include/stackchan/timeline.hpp) の配列を渡す。各区間でレーン、開始オフセットと所要時間（ms）、イージング、終了値を指定し、必要に応じて開始値を設定する。画面を閉じると、その画面から作った Timeline のハンドルも失効する。
`screen.styledBox(parent, bounds, background, style, caption, button)` は k8x12 の文字を含む矩形を1ウィジェットとして作る。`style` で文字・枠・押下時の背景色（RGB565）、枠の幅、背景の不透明度（0〜255）、左揃えと左余白を指定できる。`button` を有効にすると `onTap` にそのハンドルが届く。[UI Playground の使用例](../../packages/examples/mini_app_ui_sample/mod.cpp)

## 実装と互換性

| 領域 | 移植内容 |
| --- | --- |
| MOD の境界 | SDK の `StackchanContext`、起動・初期化・タッチ・終了フック、型付き `Result`、逆順の資源解放。ホストと MOD の間では固定幅の数値と長さ付きのバッファを渡す。 |
| 描画 | LCD を専用タスクが所有する。各フレームの先頭で表情とアニメーションの状態をコピーし、ロックを解放してから RGB565 の帯に描く。ネットワーク待ちと音声処理は MOD 側で行う。 |
| 表情と UI | 標準の顔、手振り、小物、表情エフェクト、ドロワーのアクション行とアイコン、スクロール、選択イベント。任意の Piu ビューと MOD 独自のアトラスには個別の移植が必要。 |
| 音声 | マイクとスピーカーの排他利用、PCM 転送、履歴・イベントを扱う会話パイプライン、発話受理と再生完了、割り込み、終了処理。かな読みはローカルの jtts で合成する。LAN 上の VOICEVOX ENGINE を使う独立 MOD は [VOICEVOX のビルド手順](../../packages/probes/voicevox/README.md) を参照。 |
| 通信 | Wi-Fi STA と再接続。別配布の MOD から HTTP/HTTPS の GET・POST、応答の分割読み出しができる。 |
| 実機 I/O | CoreS3 の M5 ベースでサーボのトルク・姿勢と頭部 LED を操作する。他のベースでは対応機能が異なる。 |

アプリケーションの判断と入出力は分けている。たとえば `sdk/core/include/stackchan/voice.hpp` の `ConversationPipeline` は音声リースの管理、発話の投入と再生完了の確認、失敗時の中止を値と関数で表し、通信の実装は会話プロバイダが受け持つ。

C++ ホスト内の音声型は `components/voice/include/stackchan/audio_runtime.hpp`、独立配布 MOD 用の音声型は `sdk/core/include/stackchan/voice.hpp` にある。独立配布 SDK のプロバイダ契約は `sdk/core/include/stackchan/voice_contracts.hpp` にある。MOD が履歴のメモリを所有し、音声イベントとキャンセルを MOD タスクで処理する。既存の JavaScript MOD、外部の STT・LLM・WebRTC プロバイダ、カメラ、ミニアプリ、独自の画面は個別に移植する必要がある。

## 検証

`python tests/verify.py` は C++ のライフサイクル、通信待ちと描画状態の分離、音声パイプライン、幾何変換、画像との一致を確認する。ホスト用の g++、Python、Pillow と、下記の移植元コミットを含む Git チェックアウトを使う。

`tests/installed_mod` は実際の wasm3 とホストの ABI をリンクし、別々にビルドした手の小物 MOD と音声 MOD を同じプロセスで交換する。フラッシュと音声デバイスはテスト用の実装を使う。

`packages/probes/render_while_receiving` は実機向けの通信試験。PC と CoreS3 を同じ LAN につなぐ。PC の LAN アドレスに合わせて MOD をビルドし、検証サーバーを別の端末で起動してからインストールする。

```sh
python ../../packages/probes/render_while_receiving/probe.py build --origin http://192.168.1.20:4242 -o build/packages/render.scmod
python ../../packages/probes/render_while_receiving/probe.py serve --bind 192.168.1.20 --port 4242
python tools/mod.py install build/packages/render.scmod --port PORT
```

サーバーは試験ごとに異なるデータを送る。MOD が返した総バイト数とチェックサムを照合し、受信中に LCD へのフレーム転送が複数回完了したことを確認する。

[HTTPS 音声再生の実機試験](../../packages/probes/https_pcm/README.md)では、呼吸、まばたき、口パク、拍手を表示しながら音声をストリーミング再生する。LCD の転送完了時刻、スピーカーへの PCM 供給、マイクで拾った実音を記録して比較できる。

[Windows 日本語 TTS MOD](../../packages/probes/windows_tts/README.md) は新音声 I/F で本文を送り、Microsoft Haruka Desktop がリクエストごとに合成する音声を HTTPS で受信・再生する。最後の文の合成中も、それまでに届いた音声で読み上げと口パクが続く。

マイク入力から日本語で会話するには [会話 MOD の起動手順](../../packages/probes/lan_dialogue/README.md)を参照。呼吸、まばたき、口パク、拍手を表示しながら行った [CoreS3 の会話計測](docs/porting/cascaded-conversation-cores3.md)も掲載している。

## AppBar とミニアプリ

顔をタップすると AppBar が現れる。右端のメニューから DrawerMenu、右から2番目のアプリボタンから MOD が登録したミニアプリの一覧を開ける。アプリの「戻る」は顔画面に戻る。[C++ MOD の実装例](../../packages/probes/miniapp/README.md)と [CoreS3 の操作試験](docs/porting/appbar-cores3.md)を参照。

## 移植元

- [ボード](components/board/NOTICE.md)、[SCS サーボ通信](components/scs_servo/PROVENANCE.md)、[日本語音声合成](components/jtts/PROVENANCE.md) は ciniml/stackchan-idf から必要な処理を移植した。ビルド時に移植元のチェックアウトは不要。バイナリ配布時には [BMI270 のライセンス](components/board/LICENSE-Bosch) を同梱する。
- [音声コーデックの設定](components/voice/cores3_stream.cpp) は M5Stack の実装を参考にした。[ライセンス](components/voice/LICENSE-M5Stack)を参照。
- 新音声 I/F、手と小物、MOD のライフサイクルは [feat/mod-hand-prop-gestures](https://github.com/stack-chan/stack-chan/tree/c8fc50f1f53cf8df222bc977b4f468d64071687c)。このリビジョンは [DDD・ROP の変更](https://github.com/stack-chan/stack-chan/tree/58d4225af19a4c282cb677c08a299371048065bb) と [音声ストリーミングの変更](https://github.com/stack-chan/stack-chan/tree/36fa67d16f4d46b800409f70865c89407e0086b7) を含む。
- 追加の表情エフェクトは [effect-refresh](https://github.com/stack-chan/stack-chan/tree/b994b06ca4279bc69daeba40fe60b1b082f9b672)。

[ESP-IDF lint / format](quality.md)

## MOD から複数の WebSocket を使う

`<stackchan/websocket.hpp>` の `Connection` を接続ごとに保持する。次の例は制御用と再生用の接続を開く。呼び出しに成功したら、各接続で `SC_WS_CONNECTED` を受け取ってから送信できる。

```cpp
namespace ws = stackchan::websocket;
ws::Connection control, playback;
ws::ConnectionEvent<4096> event;
ws::ConnectionPayload<256> output;

stackchan::Status openBoth(stackchan::Text controlUrl, stackchan::Text playbackUrl) {
    auto status = control.open(controlUrl);
    if (status.isErr())
        return status;
    status = playback.open(playbackUrl);
    if (status.isErr())
        control.close();
    return status;
}
```

MOD の tick で `event.next(control)` と `event.next(playback)` を呼ぶ。成功時に `event.header.kind` を調べ、`SC_WS_TEXT` と `SC_WS_BINARY` では `event.bytes` から `event.header.length` バイトを読む。同じ受信バッファを使う場合は、次の呼び出し前に内容を処理する。`SC_WS_IDLE` は受信待ちを表す。送りたいバイトを `output.bytes` に書き、`output.sendText(control, length)` または `output.sendBinary(playback, length)` の戻り値を確認する。

`SC_WS_CLOSED` または `SC_WS_FAILED` を受けたら、その接続で `close()` を呼ぶと枠が空く。再接続は同じオブジェクトで `open()` を呼ぶ。古い ID は `SC_UNAVAILABLE` を返す。MOD の終了・失敗時にはホストが残った接続を解放する。

| 上限 | 容量と挙動 |
| --- | --- |
| 同時接続 | 既定接続を含めて最大 2 本。満杯のとき `open()` は `SC_BUSY` を返す。既存 MOD は従来の `openWorker()`、`WorkerEvent::next()`、`close()` を使える。 |
| URL と追加ヘッダー | URL は最大 256 バイト。ヘッダーは最大 2,048 バイトで、`wss://` のみ追加できる。各行を CRLF で終える。 |
| メッセージ | テキストとバイナリは各 32 KiB まで。受信バッファが小さいと `next()` は `SC_LIMIT` を返す。先頭のメッセージはキューに残るので、大きなバッファで再度読める。 |
| ホストの受信メモリ | worker 1 本につき PSRAM に 128 KiB のキューと 32 KiB の組み立て領域を確保する。2 本で 320 KiB。接続オブジェクト、ヘッダー、ESP-IDF クライアント、TLS のメモリは別途必要。キューがあふれると、その接続は受信済みイベントを読み出した後に `SC_WS_FAILED` を返す。 |
| ゲストのバッファ | `ConnectionEvent<N>` と `ConnectionPayload<N>` のデータ領域はそれぞれ N バイト。大きなバッファは上の例のように静的に確保して接続間で再利用できる。 |

