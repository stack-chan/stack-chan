# calibration

SCServo（SCS0009 など）を使うスタックちゃんで、パン（左右）とチルト（上下）の中心のずれ（オフセット）をサーボに保存する MOD です。

> [!WARNING]
> **この MOD は、今のホストでは起動できません。** `mod.js` は `context._driver._pan` を読みますが、今のホストの context には `_driver` がありません。そのため、ボタンが登録される前に起動時のエラーになります。どの driver の種類でも同じです。MOD がホストの正式な入口からドライバーを読むように直されるまで、下の手順は使えません。
>
> また、ソースコードの注記どおり、この MOD は作成途中です。

## 対象（MOD が直された後）

`driver.type` が `scservo` の構成を想定しています（MOD は `_driver._pan`・`_driver._tilt` に SCServo のオフセット設定を呼びます）。M5StackChan CoreS3 用のファームウェアは driver を `m5stackchan` に、Stack-chan RT 用は `dynamixel` に固定します（[プログラムのビルドと書き込み](../../../docs/setup/flashing-firmware_ja.md)）。

## 想定している使い方（今は使えません）

1. 起動すると、パンとチルトのオフセットが 0 に戻ります。いまの角度とオフセットが1秒ごとにログに出ます
2. **ボタン C**: 両方のサーボを 100 度の位置に動かし、0.5 秒後にトルクを切ります。頭を手で動かせるようになります
3. 頭を手で、正面・水平に合わせます
4. **ボタン A**: いまのパンの角度を読み、「角度 − 90」をオフセットとして設定して保存します
5. **ボタン B**: チルトで同じことをします

失敗したときは、ログに `pan offset failed` などが出ます。

## 実行

`firmware/` で実行します。

```console
$ npm run mod -- ./mods/examples/calibration/manifest.json
```
