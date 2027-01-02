# CoreS3 での ShapoUI XS Binding 比較

[2D Avatar の部品別更新](avatar-parts.md)と [Viewport3D の部分更新](viewport3d.md)も参照。

以下は初回の強制描画比較。通常の更新に対する新しい結果は [Dirty Region 比較](dirty-region.md) を参照。

通常のホストは Piu を使う。実験用の `npm run build:shapoui` だけが
`host/app/manifest_shapoui.json` で ShapoUI を組み込み、compose の UI ファクトリを切り替える。
Piu への依存が残る他のホスト機能はリンクしたまま。実機で測ったのは以下の比較用アプリ。

## 境界

- JS の MainView が robot.ui の画面遷移、ミニアプリ、Drawer のアクション、FaceState とタッチを扱う。
  setMain の戻り値は対象画面が現役の間だけ有効。画面を替えると onClose が一度だけ呼ばれる。
- XS のホストオブジェクトが C++ の MainView、DrawerSnapshot、Avatar3D と追加の ComponentTree を所有。
  ラベルやボタンは親から順に ABI の SUI_CREATE で登録し、描画とヒットテストに同じ Projection を使う。
  顔とメニューはフレームごとに準備し、320×16 RGB565 のバッファを再利用する。
  LCD への転送は Moddable の screen ドライバを使う。
- setMain / addEffect / setFace に渡す描画オブジェクトは ShapoUI 用。
  Piu Container、Piu Behavior、既存の Piu ミニアプリを自動変換する機能はない。
  ホストの公開 TypeScript 型には Piu の型が残る。現時点の利用例は JS を想定。
  container / label / button 計32ノード、テキスト63バイトまで、Drawer は16行まで。
  選択肢は簡易リスト。AppBar は常時表示。顔の指定例は `setFace('dog')` と `setFace({gesture:4})`。

```js
const close = robot.ui.setMain({
  kind: 'container', y: 44, height: 196, layout: 'column',
  children: [
    { kind: 'label', text: 'ShapoUI', height: 44 },
    { kind: 'button', text: 'Back', height: 44, onPress: () => close() },
  ],
})
```

## 再現手順

Moddable と ESP-IDF 6.1 を設定し、ESP-IDF ポートの shapo-gfx.rev が指定するリビジョンを
`../esp_idf/.shapo-gfx` に用意する。Linux / WSL の firmware/ports/moddable から実行。

```sh
node --test host/modules/ui/shapoui/controller.test.mjs
npm run benchmark:shapoui:piu
npm run benchmark:shapoui:xs
npm run build:shapoui
```

C++ は ESP-IDF ポートの検証用コピーで main/stackchan_mod.cpp の
`static expression::BalloonLayout balloonFrame;` 直後に cores3.inc を include し、通常の C++ ホストをビルド。
全方式で対象機とパーティションを確認して各比較用アプリだけを書き、USB Serial/JTAG の UIT 行を done まで記録。
今回の factory 領域は 4 MiB。Moddable フルホストは 6 MiB 超でここには入らない。
Piu は8件の Settings アイコン描画で既定の commandListLength 1024 が溢れたため4096に変更。
displayListLength は8192。AppBar の自動非表示を止めた。

## 計測結果（2027-01-02、CoreS3、320×240）

各条件24フレーム×7バッチ。先頭2バッチを除外し、残り5バッチの us / 24000 の中央値を掲載。
括弧内は描画処理に40msを超えた回数 / 120。待ち時間、Drawer の開閉アニメーションは除外。
顔は Simple の口の開度を 0.1 と 0.8 で交互に変更。部分描画時は固定状態で再描画。

|対象|Piu (ms)|ShapoUI XS (ms)|ShapoUI C++ (ms)|
|---|---:|---:|---:|
|全画面|46.03 (120)|45.47 (120)|42.18 (120)|
|AppBar 320×44|15.13 (4)|11.56 (0)|9.71 (0)|
|Drawer 160×240|71.32 (105)|29.22 (0)|31.19 (0)|

Piu は Port.invalidate から screen.context.onIdle の復帰まで、XS は prepare から screen.end まで、
C++ は layout から LCD transfer.finish までを含む。全画面では JS 側の状態更新も含む。
Piu のタイマーや追加の無効化、文字・アイコンの実装、LCD ドライバや転送待ちが異なる。
光学測定や同一ピクセルの比較、純粋な ABI 呼び出しコストの測定ではない。
部分描画は明示的に領域指定した場合。通常の XS 版 update は全画面を描く。

|計測対象（バイト）|Piu|ShapoUI XS|ShapoUI C++|
|---|---:|---:|---:|
|空き内部8bitヒープ最小|336579|356911|68387|
|空きPSRAM最小|8122604|8122656|8367580|
|XS slots + chunks 観測最大|149236|45192|対象外|
|UI生成前→ready 内部ヒープ減少|13692|10756|未測定|
|比較用アプリのバイナリ|1782928|1260928|3857776|

内部ヒープとPSRAMはバッチ終了時の空き、XS は currentHeapCount × sizeof(txSlot) + currentChunksSize。
GC前の一時オブジェクトを含み、厳密なピークや生存量ではない。両JS版の static は262144バイト。
VM内の値と空きヒープは加算できない。before はモジュール読み込み後、ready は試験開始直前。
C++ だけが他のサービスを含むホストで、UI単体の消費量は比較できない。

XS 版は計測後に子ボタンの座標入力、二重 close の検証と、吹き出し・3D指定・2D復帰の描画を実行。
3Dはメモリ不足時の2Dフォールバックを区別していない。実タッチや画像の目視比較は未実施。
