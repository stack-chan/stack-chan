# ミニアプリショーケース

1つのアーカイブから4本のミニアプリを登録します。どのアプリも AppBar の「戻る」で終了できます。

- [ｽﾀｯｸﾁｬﾝ JUMP](https://github.com/stack-chan/stack-chan/tree/develop/firmware/ports/moddable/mods/examples/stackchan_minigames/mini_app_sample) では、タップで障害物を飛び越えます。
- [ｽﾀｯｸﾁｬﾝ CATCH](https://github.com/stack-chan/stack-chan/tree/develop/firmware/ports/moddable/mods/examples/stackchan_minigames/stackchan_catch) では、3つのレーンを左右に移動して爆弾を避けながらアイテムを受け取ります。
- [UI Playground](https://github.com/stack-chan/stack-chan/tree/develop/firmware/ports/moddable/mods/examples/stackchan_minigames/mini_app_ui_sample) では、選択肢、ヘルプ、通知を試せます。
- [Touch Check](https://github.com/stack-chan/stack-chan/blob/develop/firmware/ports/moddable/mods/examples/stackchan_minigames/touch_check/miniapp.ts) では、タッチした位置と軌跡を確認できます。

## Touch Check

右上にアイコンが見えないときは、顔をタップして表示します。4つの四角のアイコンをタップし、一覧から「Touch Check」を開きます。AppBar より下を指1本でタップまたはドラッグします。十字マークが指の動きに合わせて移動します。状態（`DOWN`、`MOVE`、`UP`、`CANCEL`）と画面座標（`X`、`Y`）の表示欄に指が近づくと、表示欄は反対側の端に移ります。

画面に触れるたびに `Count` が1増え、新しい軌跡が始まります。軌跡には直近32点を表示し、同じ座標が続いた場合は1点として扱います。「戻る」で終了して開き直すと、軌跡と回数がリセットされます。

Touch Check は Piu がアプリに通知した入力を表示します。Web シミュレーターでは、ブラウザーの `touchcancel` 後も次にタップするまで `DOWN` や `MOVE` が残ることがあります。Piu からキャンセルが通知されると `CANCEL` と表示します。

## ビルド方法

外部ミニアプリの API では本体ボタンを利用できないため、JUMP と CATCH は画面のタップで操作します。どちらも `Port` が非表示になるとタイマーを停止します。

上のリンクから各アプリのソースを参照できます。`compose.mjs` は各アプリのエントリーポイントを、インポート制限に適合する1つの `miniapp.ts` にまとめます。ソースを変更したら、`firmware/` で次のコマンドを実行します。

```console
node mods/examples/stackchan_minigames/compose.mjs
npm exec biome format --write mods/examples/stackchan_minigames/miniapp.ts
npm run mod:build -- mods/examples/stackchan_minigames/manifest.json --mode=release
```

## スプライトの出典

JUMPの`stack-chan.png`は[meganetaaan/mouse-follower](https://github.com/meganetaaan/mouse-follower/blob/3258fc6d0890019a3c94024e3a456175cd563a6a/packages/mouse-follower/assets/stack-chan.png)（commit `3258fc6d`）を元にしています。CATCHのプレイヤーポーズも同画像をデザイン参照として作成しています。配布条件は[LICENSE.mouse-follower](./LICENSE.mouse-follower)を参照してください。
