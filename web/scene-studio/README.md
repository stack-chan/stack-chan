# Scene Studio

リポジトリのルートから Web ツールを起動します。

```sh
cd web
npm ci
npm run dev
```

Web ツールの一覧で **Scene Studio** を開きます。既定の URL は <http://localhost:5173/scene-studio/> です。

1. 初期サンプル「本を読む → 考える → ひらめく」を開き、目盛りをクリック、ドラッグ、または矢印キーで操作します。上段に固定された WASM シミュレーターで、その時刻の表情、手と小道具、首のポーズ、エフェクトを確認できます。スクラブすると実行中の MOD が停止し、編集カーソルのフレームが Host に表示されます。
2. ひし形のキーを選ぶと「キーの編集」で時刻と値を変えられます。スマートフォンではキーをタップするとタイムラインの下で編集欄が開きます。時刻グループを選ぶと同時刻のキーがまとまります。たとえば `2000` ms のグループを選び、`2500` ms と入力して「時刻を適用」を押します。有効な時刻入力は、別のキーを選んだときにも適用されます。重複などで適用できないときは時刻を直すか「入力を取り消す」を押します。
3. トラック上をダブルクリックすると、目盛りか近くの時刻グループにそろえて、その時刻の値でキーが追加されます。キーボードとタッチでは、トラックを選び、カーソルを動かして「キーを追加」を押せます。移動はドラッグか時刻入力で行います。削除はキーを選んで「キーを削除」を押します。長さはタイムラインの上部で変更し、横方向を広く見たいときは「＋」で拡大してスクロールします。
4. 履歴の矢印で編集を元に戻す、またはやり直せます。入力欄の外では `Ctrl+Z` / `Ctrl+Shift+Z`（macOS は `Command`）も使えます。「下書き」でブラウザーに保存した編集を選んで復元できます。別の端末からは、そのブラウザーの下書きにはアクセスできません。
5. 「ビルドして再生」を押すと、現在のシーンから XSA を生成し、シミュレーターへ読み込んで先頭から再生します。オレンジの再生ヘッドが進み、トラック左端に再生位置の値が表示されます。再生が終わると Host が描画を解放し、次にカーソルを動かすと編集位置のフレームが表示されます。
6. 「MOD 出力」を開き、「コードをコピー」を押します。出力は Host API 9 MOD の `mod.ts` に貼り付けられます。同じ画面の「MOD コード」欄から手動でコピーすることもできます。

## ブロックエディターで使う

1. Scene Studio の上部でシーン名を入力し、「ブロックエディターに送る」を押します。ブロックエディターから始める場合は、「シーンライブラリ」で「新しいシーン」を押します。
2. 保存済みのプロジェクトがない場合は、シーンを起動時に再生するブロックが入ったプロジェクトが開きます。既存プロジェクトでは、「シーンライブラリ」で対象のシーンの「再生ブロックを追加」を押し、起動時などのイベントにつなげます。「再生ブロックを表示」で配置済みのブロックに移動できます。
3. ブロックエディターで「ビルド」を押し、完了したら「シミュレーターで実行」を押します。起動時につないだシーンは MOD の起動とともに再生されます。
4. 「シーンを編集」から Scene Studio を開き、「シーンを更新」で変更を反映します。同じシーンを参照するブロックはそのまま使えます。プロジェクト操作の「ファイルとして書き出す」で、ブロックとシーンをまとめて保存できます。別のタブで保存されていたときは、メッセージから最新を読み込むか、開いているタブの変更をコピーとして保存します。

シミュレーターには手と小道具のアニメーション用マスクが含まれます。実機向けにこれらのマスクを同梱するには、Scene Studio の MOD コードと「小道具のマスク素材をダウンロード」で取得できる素材を使い、下記の手順でビルドします。

## WebMCP でタイムラインを操作する

Chrome の `chrome://flags/#enable-webmcp-testing` を有効にして再起動し、HTTPS または localhost の Scene Studio を開きます。WebMCP クライアントで開いているページのツールを検出し、次の順に呼び出します。手動でも同じタイムラインを編集できます。

1. `stackchan_scene_describe` でトラックと指定できる値を調べ、`stackchan_scene_read` で現在のシーンと `revision` を取得します。
2. `stackchan_scene_edit` に `revision` を `expectedRevision` として渡し、編集を `operations` に並べます。初期サンプルの表情キーを 2,000 ms から 2,500 ms に移し、表情を `SAD` に変える入力例です。

   ```json
   {
     "expectedRevision": "<read が返した revision>",
     "operations": [
       { "kind": "move", "track": "expression", "fromMs": 2000, "toMs": 2500 },
       { "kind": "set", "track": "expression", "atMs": 2500, "value": "SAD" }
     ]
   }
   ```

   一度に最大 100 件の操作を適用でき、画面の「元に戻す」でまとめて戻せます。キーの追加と値の変更には `set`、削除には `remove`、シーンの長さと名前の変更には `resize` と `rename` を使います。途中の操作が無効な場合やリビジョンが古い場合は、どの変更も適用されません。エラーが出たら `stackchan_scene_read` で現在の編集内容を確認してください。
3. `stackchan_scene_seek` に `{"atMs":2500}` を渡すと、シミュレーターがその時点のフレームを表示します。`stackchan_scene_play` は WASM で MOD をビルドし、シミュレーターで先頭から再生します。`stackchan_scene_read` の `preview` で進行を確認でき、`stackchan_scene_stop` で中断できます。
4. `stackchan_scene_export` は「MOD 出力」と同じ TypeScript を返します。Blockly から再生するには画面の「ブロックエディターに送る」または「シーンを更新」を使います。送り先では `stackchan_blockly_read_workspace` で対象シーンの ID を調べ、`stackchan_play_named_scene` ブロックの `SCENE_ID` に指定できます。[Blockly の WebMCP 手順](../editor/README.md#compose-blocks-through-webmcp)

## 手と小道具、首のポーズ

「手と小道具」トラックでは、一つのキーに一つのポーズやアニメーションを割り当てます。「自由に手を配置」を選ぶと、左右それぞれの表示、開き方、画面内の X・Y 座標、向きを指定できます。「マグカップで飲む」などのアニメーションはキーの時刻から一度流れ、次の「手と小道具」のキーかシーンの終了まで最後のコマを保持します。素材とコマの定義は手と小道具の Scene MOD（`7657000e`）に由来します。[コマの定義](../src/domain/scene/hand-prop-sprites.ts)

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

ブラウザー確認は、`web` で `npm run build` と `npm run preview` を実行し、プレビューを起動したまま別のターミナルから行います。`browser-check.mjs` はデスクトップ幅とモバイル幅で Studio を確認します。Chromium を自動検出できない環境では `CHROMIUM_PATH` に実行ファイルのパスを指定します。

```sh
STACKCHAN_SCENE_TEST_URL=http://localhost:4173/ node scene-studio/browser-check.mjs
STACKCHAN_SCENE_TEST_URL=http://localhost:4173/ node scene-studio/blockly-browser-check.mjs
STACKCHAN_SCENE_TEST_URL=http://localhost:4173/ node scene-studio/webmcp-browser-check.mjs
```

PowerShell の場合は先に `$env:STACKCHAN_SCENE_TEST_URL = 'http://localhost:4173/'` を実行し、続けて各 `node` コマンドを実行します。Studio のタイムライン編集と下書き復元、XSA の生成・読み込みと Host の実描画を確認できます。`blockly-browser-check.mjs` は、シーンの送信・再編集、再生ブロックの追加、ブロックエディターのシミュレーターでの再生、プロジェクトファイルの書き出し・読み込み、別タブとの保存競合の復旧を確認します。 `webmcp-browser-check.mjs` は WebMCP を有効にした一時プロファイルの Chrome で、タイムライン編集、取り消し、スクラブ、MOD の実行と停止、コード出力を確認します。

2 つのビルド済みプレビューで再生を比較するには、同じ環境で次を実行します。各版を交互に 5 回ずつ開き、初期サンプルを 6,500 ms に延長します。「ビルドして再生」を押してから XSA が読み込まれ、Host が最初の小道具の本を描画するまでの時間を計ります。その後 1 秒間のブラウザーの描画間隔と、50 ms を超えた間隔の回数を記録します。

```sh
node scene-studio/preview-benchmark.mjs http://localhost:4195/ http://localhost:4197/
```
