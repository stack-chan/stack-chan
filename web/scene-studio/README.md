# Scene Studio

リポジトリのルートから Web ツールを起動します。

```sh
cd web
npm ci
npm run dev
```

Web ツールの一覧で **Scene Studio** を開きます。既定の URL は <http://localhost:5173/scene-studio/> です。

1. 初期サンプルは「本を読む → 考える → ひらめく」です。上段の「ビルドして再生」を押すと、現在のタイムラインから MOD をビルドして WASM シミュレーターで先頭から再生します。再生中はオレンジの再生ヘッドとトラック左端の値が動きます。
2. 目盛りを使うと編集カーソルだけが移動し、各トラックのその時刻での値を確認できます。ひし形のキーを選ぶと時刻と値が編集できます。上段の時刻グループを選ぶと同時刻のキーをまとめて移動できます。たとえば `2000` ms のグループを `2500` ms に変更します。
3. トラックを選び、カーソルを空いている位置へ動かして「キーを追加」を押します。不要なキーは選んで「キーを削除」を押します。長さは上部で変更できます。編集はページを開いている間保持されます。
4. 「コードをコピー」で Host API 9 MOD の `mod.ts` に貼り付けられるコードを取得します。クリップボードが使えない場合は「MOD コード」欄から手動でコピーできます。

WASM 再生には、既存の Web シミュレーターの Host API 9 対応 `web/simulator/mc.js` と `web/simulator/mc.wasm`、およびブロックエディタと共通の MOD ビルド資産が必要です。ローカル作業ツリーにシミュレーター資産がない場合は、Moddable SDK と Emscripten を設定した環境で [WASM のビルド手順](../../docs/migrations/moddable-9.5_ja.md) に沿って `firmware` から `npm run build:wasm` を実行します。タイムライン編集とコードのコピーはシミュレーター資産がない環境でも使えます。

デスクトップ幅とモバイル幅でのブラウザー確認は、Vite を起動したまま `web` で実行できます。Chromium を自動検出できない環境では `CHROMIUM_PATH` に実行ファイルのパスを指定します。

```sh
STACKCHAN_SCENE_TEST_URL=http://localhost:5173/ node scene-studio/browser-check.mjs
```

PowerShell の場合は先に `$env:STACKCHAN_SCENE_TEST_URL = 'http://localhost:5173/'` を実行し、次に `node scene-studio/browser-check.mjs` を実行します。
