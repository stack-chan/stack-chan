# m5stackchan_smoke

M5StackChan CoreS3 のサーボ電源と頭の LED が動くかを、手元の実機で短く確かめるための MOD です。秘密情報やネットワークの設定は要りません。

起動の約1秒後に、トルクを入れる → 正面 → 小さく左右・上下 → 正面 → トルクを切る（エラーがあっても切る）→ LED を赤・緑の点滅・虹色・消灯、の順で動きます。

## 実行

`firmware/` で実行します。

```console
$ npm run mod:m5stackchan_cores3 -- ./mods/examples/m5stackchan_smoke/manifest.json
```

`xsbug` のログに `[M5StackChan CoreS3 smoke] complete` が出れば、一通り実行されています。動きは小さくしてありますが、実行前に頭の周りを空けてください。

ホストのビルド、ログの一覧、自動で確かめる `npm run test:device` については、[M5StackChan CoreS3 smoke check](../../../docs/host/m5stackchan-cores3-smoke.md)（英語）を見てください。
