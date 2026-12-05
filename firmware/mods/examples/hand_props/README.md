# 手と小道具のアニメーション

起動時にマイクが表示されます。顔画面をタッチするたびに次のアニメーションに進み、14種類を一周するとマイクに戻ります。小道具は固有の色で描き、手は顔のパレットに合わせます。

1. マイク、本、ギター、マグカップ
2. ボンゴ、レコード、キーボード、左右の操縦桿、ハンドル
3. カメラ、泡立て器、絵筆、じょうろ、虫眼鏡

カラー表示に対応したホストファームウェアを使います。MODは `firmware/` でビルドします。

```sh
npm run mod:build -- mods/examples/hand_props/manifest.json
```

別のアニメーションを追加するときは、MODのマニフェストに顔の主色と副色で描く2枚のマスクを登録します。小道具に固有の色を付ける場合は、色ごとのマスクを同じ座標で用意し、`colorLayers` に渡します。各アニメーションの `propColors` には、マスクと同じ順で `#rrggbb` 形式の色を指定します。

定義には表示位置とサイズ、各コマの画像内座標と表示時間を指定します。移動する部分だけを再描画する場合は、前のコマから変わる範囲を `damage` に指定します。先頭コマの `damage` は末尾コマからの変化分です。

```ts
import { HandPropAnimation } from 'stackchan/ui/hand-props'

const player = HandPropAnimation.create({ ui, primary, secondary, colorLayers, animations })
scope.own(() => player.close())
player.play('sing', { x: 160, y: 128 })
```

`ui` と `scope` は `defineMod` の `setup` から受け取り、`primary` と `secondary` はMODのマスクを読み込んだPiuの `Texture` を渡します。座標は顔のエフェクト領域の左上を原点とするピクセル指定です。位置を省略すると、アニメーションの定義にある位置で再生します。この例の `colorLayers` には輪郭・塗り・アクセントの順に、`mod.ts` と同じ3枚の `Texture` を渡します。実際の定義と呼び出しは [sprites.ts](sprites.ts) と [mod.ts](mod.ts) にあります。

## アトラスとプレビューGIFの再生成

ジェスチャのコマは [build-prop-atlas.mjs](tools/build-prop-atlas.mjs)、[music-and-controls.mjs](tools/music-and-controls.mjs)、[tools-and-props.mjs](tools/tools-and-props.mjs) で編集します。

GIFを生成する場合は、各コマの表示時間（`holdMs`）を10ミリ秒の正の倍数にします。MOD再生自体はこの制約を受けません。

Node.jsとModdable SDKを使えるLinux環境で、`firmware/` から実行します。最初に `npm ci` で開発用依存関係をインストールします。

```sh
node mods/examples/hand_props/tools/build-prop-atlas.mjs
npm run test:hand-prop-render
node mods/examples/hand_props/tools/make-preview-gifs.mjs
```
