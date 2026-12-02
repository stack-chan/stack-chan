# 顔デザインの切り替え

画面中央をタップするたびに、独立配布の C++ MOD が `ctx.ui.setFace(name)` で顔を交換する。順番は `simple`、`small-face`、`dog`、`image`、`jitome`、`deal-with-it`、`relaxed`、`stackchan-demo`。元の Drawer の `image` は目・まぶた・口を個別に描く顔で、`stackchan-demo` は頭と手を含む元の標準画像アバターを表示する。

続けてタップすると、標準画像アバターが喜び・悲しみ・怒りに切り替わる。次の2画面では `image` の目が正面から左右別々の方向へ動く。最後の `simple` では呼吸、まばたき、サッカードを再開し、もう一度タップすると最初の静止顔に戻る。`ctx.face.setGaze(eye, x, y)` の座標範囲は各軸 −1 から 1。自動モーションの停止と再開には `ctx.ui.setFaceMotionEnabled(enabled)` を使う。

## 検証

`stackchan-idf/` で実行する。実機試験ではタッチ試験コンソールを有効にしたホストと、ESP-IDF のシリアル用 Python 環境、ネイティブの g++ が必要になる。

```sh
python tools/mod.py build packages/probes/face_gallery/mod.cpp -o build/packages/examples/face-gallery.scmod
python tools/mod.py install build/packages/examples/face-gallery.scmod --port COM12
python tests/hil/face_cores3.py --port COM12
```

CoreS3（COM12）で、AppBar より下の 320×196 画素を LCD へ転送したときの CRC をデスクトップで描いたフレームと照合した。8 デザイン、標準画像アバターの 4 表情、左右独立の視線変更、呼吸、サッカードの 3 状態、および静止顔への復帰が一致した。カメラや目視による検査はこの試験の対象外。

Linux の `python3 components/expression/tests/verify.py` は、8 デザイン・4 表情で全画面描画と分割描画を照合する。標準画像アバターの喜び・片目閉じ・口開けのフレームは、元の PNG を別途合成した画素とも比較する。図形で表現する顔は C++ で輪郭を再構成しているため、元の Piu のアンチエイリアスと画素単位で一致するかは未検証。

MOD が追加する画像パック、Avatar DSL のカスタム顔、ユーザー定義モーションの登録は別途移植が必要。
