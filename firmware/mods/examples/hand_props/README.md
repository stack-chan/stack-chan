# 手と小道具のScene

起動するとマイクを持った手が現れます。タッチパネルをタップするかAボタンを押すと、本、ギター、マグカップ、ボンゴ、レコード、キーボード、操縦桿、ハンドル、カメラ、泡立て器、絵筆、じょうろ、虫眼鏡の順に切り替わります。最後の次はマイクに戻ります。

この例には、オブジェクトの重ね描画に対応したホストが必要です。手の輪郭と内側には顔の主色と副色を使います。小道具にはそれぞれの固有色を使います。

## ビルド

`firmware/` から次を実行します。

```sh
npm run mod:build -- mods/examples/hand_props/manifest.json --mode=release
```

## 別のSceneで再生する

サンプルの [timeline.js](timeline.js) にある `handPropTimeline('play-guitar')` は、ギターを弾く1周期分のタイムラインを返します。`context.scene.create(timeline)` でSceneを作り、`play()` で再生します。各コマの `object.layers` には、描く順にマスクのリソース名、切り出す左上座標、色を指定します。各マスクから切り出す幅と高さ、画面上の位置はオブジェクトで共通です。色にはRGB値、または顔の配色を参照する `primary` と `secondary` を指定できます。

## 素材を再生成する

`firmware/` で `npm ci` を実行してから、以下を実行します。テストは全80種類の手の向きに画素があることを調べ、5枚のPNGとコマの定義を再生成して同梱ファイルと照合します。

```sh
node mods/examples/hand_props/tools/build-prop-atlas.mjs
node --test mods/examples/hand_props/atlas.test.mjs
```
