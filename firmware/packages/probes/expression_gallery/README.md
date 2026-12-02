# 顔画面の表示試験

画面中央をタップするたびに、標準顔の表情、手の動き、小物、エモーティコンの順で表示を切り替える。最後に拍手・ボンゴ・ハートを同時に表示し、次のタップで通常の顔に戻る。

## COM12 の実測

2026-11-30 に CoreS3 で39回の表示を確認した。対象は表情8種、手の動き3種、小物14種、エモーティコン12種、重ね合わせと全消去。手・小物・エモーティコンでは各選択で少なくとも2種類の描画状態を確認した。驚きのエモーティコンは時間経過で消え、本の小物はページをめくった。

実機試験は USB からタップ座標を送り、LCD に転送した RGB565 の44〜239行目の CRC32 を、同じ時刻・表情・目・口で描画したデスクトップ版と照合する。上端の AppBar と重なる部分、液晶パネルの発色、移植元との見た目の一致はこの試験の対象外。標準顔の `doubtful`・`cold`・`hot` は現在 `neutral` と同じ輪郭になる。

## 再現手順

`CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y` のホストを使う。以下を `stackchan-idf` から実行する。ホスト PC には C++17 対応の g++、ESP-IDF の Python 環境、MOD ビルド用の wasm32 コンパイラーが必要。

```sh
python tools/mod.py build packages/probes/expression_gallery/mod.cpp -o build/packages/expression-gallery.scmod
python tools/mod.py install build/packages/expression-gallery.scmod --port COM12
python tests/hil/expression_cores3.py --port COM12
```
