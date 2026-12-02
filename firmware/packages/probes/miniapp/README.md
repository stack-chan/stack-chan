# C++ MiniApp のサンプル

顔をタップし、AppBar のアプリ一覧から **About** を選ぶと、タップ回数を表示する。左上の戻るボタンで顔に戻る。**Quick smile** は起動直後に自分で閉じ、終了処理で表情を笑顔にする。

`onContextCreated` で `ctx.ui.miniApps.registerApp({handle, id, title, icon, 0})` を呼ぶ。ホストは一覧と AppBar、MOD はその下の幅 320 px、高さ 196 px の表示内容を担当する。選んだ項目のハンドルが `onMiniAppCreate` に渡る。`setView` で UTF-8 テキストを最大 256 バイト表示できる。`onMiniAppTouch` は、この領域の左上を原点とする座標を受け取る。

戻るボタン、`ctx.ui.miniApps.close()`、実行中のアプリの登録解除、MOD の通常終了で `onMiniAppDispose` が呼ばれる。アプリが取得した資源はここで解放する。登録を個別に解除するには `unregisterApp(id)` を使う。MOD の終了時にはホストがすべての登録を消去する。

ゲーム画面は `MiniAppCanvas<N>` の `clear`、`rect`、`sprite` で組み立て、`ctx.ui.miniApps.present(frame)` でまとめて表示する。1 フレームの上限は 128 命令。矩形には RGB565 色と 0〜255 の不透明度を指定できる。`setSprite` で幅と高さが各 64 px までの RGB565 画像と透過色を登録すると、同じ画像を毎フレーム再送せずに描画できる。画像は実行中のアプリごとに 16 スロット、合計 32 KiB まで。

`scheduleFrame(handle, delayMs)` は指定時間が過ぎた後に `onMiniAppFrame` を一度呼ぶ。継続するときはコールバックで次回を予約する。アプリを閉じると予約は解除される。会話側の `ctx.lifecycle.schedule` は別の予約を保持する。どちらも同じ MOD ワーカー上で順番に実行されるため、長い処理中はコールバックの開始が遅れる。押した瞬間に反応するゲームは `onMiniAppTouchBegin` でビューポート内の座標を受け取る。

`stackchan-idf` ディレクトリからビルドする。

```sh
python tools/mod.py build packages/probes/miniapp/mod.cpp -o build/packages/probes/miniapp.scmod
```
