# light

元の `firmware/mods/examples/light` の操作を CoreS3 の頭部 LED に割り当てる。A を押すたびに赤・緑・青の順で点灯し、B で消灯、C で虹にする。消灯や虹を選んでも、次の A は前回の続きの色になる。元の設定名 `a` に対応する C++ ホストの LED 名は `head`。

物理 A/B/C のない CoreS3 では、顔画面の AppBar 右上から Drawer を開き、**A: Next color**、**B: Off**、**C: Rainbow** を選ぶ。物理ボタンがある機種では、そのボタンが押された時に同じ操作を行う。

```sh
python tools/mod.py build packages/examples/light/mod.cpp -o build/packages/examples/light.scmod
python tools/mod.py install build/packages/examples/light.scmod --port COM6
```

PC 試験の CTest 名は `package-light`、`light-guest`。wasm3 で物理ボタンのみ、Drawer のみ、両者混在の3構成を確認する。LED がない場合と登録途中で失敗した場合も試す。

実機試験にはタッチコンソールを有効にしたホストと、退避先を指定する。配布版で Drawer の開閉を確認した後、同じゲストの入口で LED 更新ログだけを有効にした診断版を実行する。最後に待機スロット全体を復元して照合し、それまで使用中だった世代で起動したことを確認する。COM6 では全12個を対象に赤・緑・消灯・虹・青・赤の順で PY32 が更新を受理した。実際に発光した色の光学測定は未実施。

```sh
python tools/mod.py build packages/examples/light/trace.cpp -o build/packages/examples/light-trace.scmod
python tests/hil/light_example_cores3.py --port COM6 --package build/packages/examples/light.scmod --trace-package build/packages/examples/light-trace.scmod --backup build/light-before.bin
```
