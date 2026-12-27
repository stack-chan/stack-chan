# MODとサンプル

[English](./README.md)

**MOD**は、ｽﾀｯｸﾁｬﾝのホストファームウェア上で動くユーザーアプリケーションです。

## MODを試す

公開MODは[MOD Gallery](https://stack-chan.github.io/stack-chan/web/mod-gallery/)から探せます。
名前や機能で検索し、シミュレーターまたは実機で試せます。
ブロックで作られたMODは、ブロックエディタで変更できます。

MODを選ぶときは、カードに表示される使用機能と対応機種を確認してください。
外部サービスやネットワークを使うMODは、リンク先のソースコードも確認してから書き込んでください。
実機へ書き込むときは、Galleryが対象チップ、XSバージョン、ファームウェア互換性を自動で検査します。

[![MOD Galleryの画面](../../../../docs/images/web-tools/mod-gallery-ja.png)](https://stack-chan.github.io/stack-chan/web/mod-gallery/)

このディレクトリの[`examples`](./examples/)には、APIの学習、テスト、ローカル開発に使えるMODのソースコードがあります。
その一部はGalleryにも掲載されています。
現在、Galleryと`examples`の収録内容は一致していませんが、今後そろえていく予定です。

## MODを作る

### ブラウザーで作る

[ブロックエディタ](https://stack-chan.github.io/stack-chan/web/editor/)では、Blocklyで処理を組み立て、ブラウザー内でMODをビルドできます。
作成したMODは[シミュレーター](https://stack-chan.github.io/stack-chan/web/simulator/)で確認し、対応する実機へ書き込めます。
最初のプロジェクトは[ブロックエディタのチュートリアル](https://stack-chan.github.io/stack-chan/web/editor/tutorial.html)に沿って作成できます。

[![ブロックエディタの画面](../../../../docs/images/web-tools/block-editor-ja.png)](https://stack-chan.github.io/stack-chan/web/editor/)

### ソースコードから作る

MODはJavaScriptまたはTypeScriptのモジュールとして実装できます。
TypeScriptのMODでは、Stack-chanのcapability APIが公開する型とModdableのモジュール指定子を使用します。

[MOD CLIのガイド](../tools/mod-cli/GUIDE.ja.md)は、[00-helloから08-cameraまでのTypeScriptサンプル](../tools/mod-cli/examples/)を使ってビルド方法と各APIの使い方を説明します。

ローカル環境からMODを書き込む場合は、`firmware`ディレクトリで`manifest.json`を指定します。

```console
npm run mod -- mods/examples/media_player/manifest.json
```

環境構築、ターゲット別のコマンド、書き込み方法は[プログラムのビルドと書き込み](../docs/setup/flashing-firmware_ja.md)を参照してください。

### ドロワーから専用画面を開く

1. `context.ui.drawer.addDrawerButton()`でドロワーにボタンを登録します。コールバックでは、専用画面を開く前に`context.ui.closeDrawer()`を呼びます。
2. `context.ui.setMain(content, { onClose })`で画面を開きます。戻り値の関数を戻るボタンから呼びます。
3. `onClose`で画面のタイマーや購読を解除します。画面の置き換えが予約されていると、`setMain()`が戻る前に`onClose`が呼ばれることがあります。戻り値の関数を画面が開いている印にする場合は、`onClose`がまだ呼ばれていないときだけ保存します。`defineMod()`の`setup`で受け取ったコンテキストから登録したドロワーボタンは、MODの終了時に削除されます。

日本語を表示するラベルには、ホストのフォント`k8x12-12`を使います。

## MODの実行モデル

ホストは `mod` モジュールの名前付きエクスポートから[フック](../host/app/app-behavior.ts)を読み込みます。
MODが定義したフックでは、ホストは既定のフックに代えてMODのフックを実行します。
MODが省略したフックや `undefined` としてエクスポートしたフックには、既定のフックがあればそれを使います。
`mod` モジュールがない場合や読み込みに失敗した場合は、ホストは既定の動作に戻ります。

MODは、対象機種とホストが使用するXSバージョンに合わせてビルドする必要があります。
WASMホストで使う場合も、`lin`などTypeScriptをサポートするターゲットでビルドした`.xsb`またはアーカイブを読み込みます。

表示文字列は[`context.i18n`を使ったファームウェアのローカライズ](../docs/mod/localization_ja.md)に従って追加します。
顔画面とホストのAppBarを維持したままPiu UIを追加する場合は、実験的な[ミニアプリ](../docs/mod/mini-apps_ja.md)を利用できます。

[00-hello](../tools/mod-cli/examples/00-hello/mod.ts)は、`defineMod()`の`setup`で吹き出しを表示します。

`npm run test:unit` で実行される[ホストの動作テスト](../host/app/__tests__/app-behavior.test.ts)では、`onContextCreated` だけを定義したMODでも既定の `onLaunch` が使われることと、MODがない場合や読み込みに失敗した場合に既定の動作へ戻ることを確認しています。

## 代表的なソース例

| サンプル | 確認できる機能 |
| --- | --- |
| [`stackchan_minigames`](./examples/stackchan_minigames/) | JUMP、CATCH、UI Playground、Touch Checkを収録したミニアプリショーケース |
| [`ai_conversation`](./examples/ai_conversation/) | プッシュ・トゥ・トークとLive WebRTCの音声対話 |
| [`pose_sync`](./examples/pose_sync/) | Local Peerで端末間の首の向きを同期 |
| [`dock_bridge`](./examples/dock_bridge/) | M5StackChan CoreS3でUSB Dockの会話を操作 |
| [`media_player`](./examples/media_player/) | PodcastとWebRadioをまとめたメディアプレーヤー |
| [`m5stackchan_smoke`](./examples/m5stackchan_smoke/) | [M5StackChan CoreS3のサーボ電源とヘッドLEDの確認](../docs/host/m5stackchan-cores3-smoke.md) |

## 参考資料

- [MOD実装ガイド (Host API 9)](../docs/mod/implementation-guide_ja.md)
- [プログラムのビルドと書き込み](../docs/setup/flashing-firmware_ja.md)
- [ファームウェアAPI](../docs/mod/api_ja.md)
- [MODパッケージ仕様](../../../../docs/specs/stackchan-mod.md)
- [ローカライズ](../docs/mod/localization_ja.md)
- [ミニアプリ（実験的）](../docs/mod/mini-apps_ja.md)
