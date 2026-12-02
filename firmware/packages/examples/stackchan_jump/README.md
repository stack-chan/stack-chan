# スタックチャン JUMP

顔画面の AppBar からアプリ一覧を開き、「ｽﾀｯｸﾁｬﾝ JUMP」を選ぶ。画面を押すとジャンプする。サボテンを越えて左端まで見送るとスコアが増え、4 点ごとに速度が上がる。衝突したらタップして最初から遊べる。

`stackchan-idf` ディレクトリで単独の MOD をビルドできる。

```sh
python3 tools/mod.py build packages/examples/stackchan_jump/mod.cpp -o build/packages/examples/stackchan_jump.scmod
```

会話 MOD でも同じ `jump.hpp` を使う。`setup` がアプリを登録し、`create` が8枚のスプライトを準備する。`frame` はミニアプリ専用の40ミリ秒タイマーから呼び、`touch` は指が画面に触れた時に呼ぶ。`dispose` でゲームを終了する。

ゲームの移植元は `firmware/mods/examples/mini_app_sample/miniapp.ts`。画像は同じサンプルの `assets/stack-chan.png` の上2段を32×32ピクセル単位で読み、透明色を持つ RGB565 に変換した。画像のライセンスは [LICENSE.mouse-follower](LICENSE.mouse-follower) を参照。

```sh
g++ -std=c++17 -O2 -Wno-attributes -I../abi/include -Isdk/core/include packages/examples/stackchan_jump/test.cpp -o /tmp/test-jump
/tmp/test-jump
```

## CoreS3 での操作確認

2026-11-30 に COM12 で会話 MOD（世代20）を使って確認した。アプリ一覧には「会話情報」と「ｽﾀｯｸﾁｬﾝ JUMP」が並ぶ。JUMP を選んでゲーム領域を押し、着地後に左上の「戻る」を押すと顔画面に戻った。

検証では USB からタッチ座標を送り、実機のタッチ処理と LCD 転送を通した。押す前は地上の画素 (64, 206) がスプライト色 `0x6312`、55 px 上の (64, 151) が背景色 `0xf79b` だった。押した後は上の画素にスプライト色が現れ、地上の画素はいったん背景色になった。指を離した後、地上の画素がスプライト色に戻った。戻る操作の後は、実行中のアプリが0件になった。

同じ試験は、検証ホストの `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE` を有効にし、ESP-IDF の Python 環境から実行できる。

世代20では「戻る」の直後に会話 MOD のマイク再開処理がスタックオーバーフローを起こし、一覧のボタンが消える場合があった。世代21では顔に戻った後に AppBar がいったん隠れるまで待ち、再表示した一覧アイコンの四つのマスを LCD 転送画素で検査する。さらに一覧を開き直して「会話情報」が起動することを確認する。

```sh
python tests/hil/jump_cores3.py --port COM12
```

世代21では、最初のサボテンが画面に入るフレームで wasm3 のネイティブスタック上限に達し、ゲームが終了することがあった。COM12 ではゲーム起動後にタップせず待つだけでも再現した。世代22では背景・サボテン・得点などの描画命令を保持し、通常のフレームでは移動する部分の座標とスプライト番号を更新する。キャンバスは起動時に確保した領域を使い回す。

世代22の実機試験では、最初のサボテンとの衝突、ゲームオーバー画面の右側を押して再スタート、次のサボテンをジャンプで越えて「001」に加点、戻る操作後の登録2件の保持まで確認した。
