# 会話の吹き出し

起動時に移植元の `hello_balloon` と同じ「Hello from a MOD!」を表示する。顔をタップした後もこの挨拶を表示する。

```sh
python tools/mod.py build packages/examples/hello_balloon/mod.cpp -o build/packages/examples/hello_balloon.scmod
python tools/mod.py install build/packages/examples/hello_balloon.scmod --port COM12
```

日本語への切り替え、本文更新、2行表示、自動折り返し、消去は試験用 MOD で確認できる。

```sh
python tools/mod.py build tests/fixtures/balloon_gallery/mod.cpp -o build/packages/balloon-gallery.scmod
python tools/mod.py install build/packages/balloon-gallery.scmod --port COM12
python tests/hil/balloon_cores3.py --port COM12
```

実機試験は `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE` を有効にしたホストで行う。日本語の文字画素、固定行と折り返し時の高さ、消去後の顔の背景を、表示転送完了後の RGB565 値で確認する。

MOD から `ctx.ui.showBalloon(text, options)` を呼ぶと、画面左右に16 px、下に12 pxの余白を取って本文を折り返す。高さは最低44 px。位置・幅・高さと四方向のしっぽは `ShowBalloonOptions` で変更できる。`ctx.ui.showBalloonLines(lines, options)` には折り返し済みの1〜8行を渡す。`ctx.ui.hideBalloon()` で消去する。1回の本文は合計1024 UTF-8バイトまで。ホストは受理済みの本文を保持し、不正なUTF-8や行数の更新が来ても表示を維持する。

描画には移植元の `bubble.png` と、同梱の k8x12（Copyright © 2015–2021 Num Kadoma）の文字リストから生成したビットマップを使う。固定サイズのホスト状態に収め、画面の各帯を描くときの動的確保を避けた。アプリ一覧・ミニアプリ上には吹き出しを描かず、MOD の終了時に消去する。
