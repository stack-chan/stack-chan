# C++ MiniApp のサンプル

顔をタップし、AppBar のアプリ一覧から **About** を選ぶと、タップ回数を表示する。左上の戻るボタンで顔に戻る。**Quick smile** は起動直後に自分で閉じ、終了処理で表情を笑顔にする。

`onContextCreated` で `ctx.ui.miniApps.registerApp({handle, id, title, icon, 0})` を呼ぶ。ホストは一覧と AppBar、MOD はその下の幅 320 px、高さ 196 px の表示内容を担当する。選んだ項目のハンドルが `onMiniAppCreate` に渡る。`setView` で UTF-8 テキストを最大 256 バイト表示できる。`onMiniAppTouch` は、この領域の左上を原点とする座標を受け取る。

戻るボタン、`ctx.ui.miniApps.close()`、実行中のアプリの登録解除、MOD の通常終了で `onMiniAppDispose` が呼ばれる。アプリが取得した資源はここで解放する。登録を個別に解除するには `unregisterApp(id)` を使う。MOD の終了時にはホストがすべての登録を消去する。

`stackchan-idf` ディレクトリからビルドする。

```sh
python tools/mod.py build packages/miniapp/mod.cpp -o build/packages/miniapp.scmod
```
