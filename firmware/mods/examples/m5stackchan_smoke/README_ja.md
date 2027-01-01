# m5stackchan_smoke

M5StackChan CoreS3 のサーボ電源と頭の LED が動くかを、手元の実機で短く確かめるための MOD です。秘密情報やネットワークの設定は要りません。

起動の約1秒後に、トルクを入れる → 正面 → 小さく左右・上下 → 正面 → トルクを切ろうとする（途中でエラーがあっても試みる）→ LED を赤・緑の点滅・虹色・消灯、の順で動きます。

## 実行

`firmware/` で実行します。

```console
$ npm run mod:m5stackchan_cores3 -- ./mods/examples/m5stackchan_smoke/manifest.json
```

`xsbug` のログの `[M5StackChan CoreS3 smoke] complete` は、MOD が最後まで進んだことだけを示し、サーボの手順が成功したことは示しません（トルクを入れるのに失敗すると、姿勢の手順は飛ばされ、LED の手順と `complete` はそのまま出ます）。`servo: error` や `servo: torque off error` の行が無いことも確かめてください。`servo: torque off error` が出たときは、トルクが入ったままの可能性があります。動きは小さくしてありますが、実行前に頭の周りを空けてください。

ホストのビルド、ログの一覧、自動で確かめる `npm run test:device` については、[M5StackChan CoreS3 smoke check](../../../docs/host/m5stackchan-cores3-smoke.md)（英語）を見てください。
