# Scene Studio

リポジトリのルートから Web ツールを起動します。

```sh
cd web
npm ci
npm run dev
```

Web ツールの一覧で **Scene Studio** を開きます。既定の URL は <http://localhost:5173/scene-studio/> です。

1. 初期サンプルは「本を読む → 考える → ひらめく」です。目盛りをクリック、ドラッグ、または矢印キーで操作すると、上段の WASM シミュレーターでその時刻の表情、手と小道具、首のポーズ、エフェクトを確認できます。スクラブ時は実行中の MOD を停止し、Host に編集カーソルのフレームを直接表示します。
2. ひし形のキーを選ぶと時刻と値が編集できます。時刻グループは同時刻のキーをまとめて移動します。キーとグループはドラッグで移動でき、目盛りに応じた刻みに吸着します。正確な移動には時刻の入力欄を使います。たとえば `2000` ms のグループを選び、`2500` ms と入力して「時刻を適用」を押します。「＋」で拡大するとタイムラインを横にスクロールできます。
3. トラック上の追加したい位置をダブルクリックすると、目盛りの刻みにそろい、その時刻の値でキーが作られます。近くに時刻グループがあればそちらの時刻にそろい、そのトラックにキーがあればその値を保持します。キーボードやタッチでは、トラックを選び、カーソルを動かして「キーを追加」を押せます。不要なキーは選んで「キーを削除」を押します。長さはタイムラインの上部で変更できます。編集はページを開いている間保持されます。
4. 「ビルドして再生」を押すと、現在のシーンから XSA を生成し、シミュレーターへ読み込んで先頭から再生します。再生中はオレンジの再生ヘッドとトラック左端の値が動きます。再生が終わると Host が描画を解放し、次にカーソルを動かすと編集位置のフレームが表示されます。
5. 「コードをコピー」で Host API 9 MOD の `mod.ts` に貼り付けられるコードを取得します。クリップボードが使えない場合は「MOD コード」欄から手動でコピーできます。

## 手と小道具、首のポーズ

「手と小道具」トラックでは、一つのキーに一つのポーズやアニメーションを割り当てます。「自由に手を配置」を選ぶと、左右それぞれの表示、開き方、画面内の X・Y 座標、向きを指定できます。「マグカップで飲む」などのアニメーションはキーの時刻から一度流れ、次の「手と小道具」のキーかシーンの終了まで最後のコマを保持します。素材とコマの定義は手と小道具の Scene MOD（`7657000e`）に由来します。[コマの定義](../src/features/scene-studio/hand-prop-sprites.ts)

「首のポーズ」トラックでは、ヨー（左右）とピッチ（上下）を度で入力します。「首を正面に戻す」で両方を 0 度に設定できます。コピーする MOD コードでは、Host API の単位に合わせてラジアンで出力します。

「サンプル」から、初期サンプルのほかに、旧 Scene MOD の考えるポーズとひらめき、現行 01-scene のハートを試せます。旧 Scene MOD のサンプルでは、500 ms に首のポーズも変わります。ドロワーやタッチによる再生操作は元の MOD で確認できます。[旧 Scene MOD](https://github.com/stack-chan/stack-chan/blob/95a3d3cbe1263f7a9fee8a08af99f4a897fe66d7/firmware/mods/examples/scene/mod.js)・[現行 01-scene](../../firmware/tools/mod-cli/examples/01-scene/mod.ts)

小道具アニメーションを含む MOD を動かすには、`fd16ad0e` で導入された Scene のレイヤー描画に対応した Host が必要です。[Scene の公開型](../../firmware/typings/scene.d.ts)

「小道具のマスク素材をダウンロード」で ZIP を取得し、リポジトリの `firmware/mods/examples/my-scene/` に展開します。コピーしたコードを `manifest.json` と同じ場所の `mod.ts` に保存し、通常の MOD ビルドを実行します。

```sh
cd firmware
npm run mod:build -- mods/examples/my-scene/manifest.json --mode=release
```

## プレビュー環境

WASM プレビューには、Scene Studio に対応したこのリビジョンの Host からビルドした `web/simulator/mc.js` と `web/simulator/mc.wasm`、およびブロックエディタと共通の MOD ビルド資産が必要です。資産がない場合や以前のビルドを使っている場合は、Moddable SDK と Emscripten を設定した環境で `firmware` から `npm run build:wasm` を実行します。タイムライン編集とコードのコピーはシミュレーター資産がない環境でも使えます。[WASM のビルド手順](../../docs/migrations/moddable-9.5_ja.md)

プレビューはブラウザーの 3D シミュレーターで、首の動きと 320 × 240 の WASM Host の画面を表示します。実機の表示と首の可動範囲は対象機種と Host の設定に依存します。

デスクトップ幅とモバイル幅でのブラウザー確認は、Vite を起動したまま `web` で実行できます。Chromium を自動検出できない環境では `CHROMIUM_PATH` に実行ファイルのパスを指定します。

```sh
STACKCHAN_SCENE_TEST_URL=http://localhost:5173/ node scene-studio/browser-check.mjs
```

PowerShell の場合は先に `$env:STACKCHAN_SCENE_TEST_URL = 'http://localhost:5173/'` を実行し、次に `node scene-studio/browser-check.mjs` を実行します。
