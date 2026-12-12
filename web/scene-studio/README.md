# Scene Studio

Node.js と npm が使える環境で、リポジトリのルートから次を実行します。

```sh
cd web
npm ci
npm run dev
```

Vite が表示する URL に `scene-studio/` を付けて開きます。既定の URL は
<http://localhost:5173/scene-studio/> です。Web ツール一覧からも開けます。

1. 開くと「本を読む → 考える → ひらめく」のサンプルが表示されます。2 番目のキーフレームを選び、時刻を `2500` ms に変更して「時刻を適用」を押します。
2. 表情、手のポーズ、小道具、エフェクトを変更すると、そのキーフレームにすぐ反映します。スライダーを動かして切り替わりを確認し、「再生」で現在位置から再生します。最後まで進むと「もう一度再生」で先頭に戻って再生できます。
3. 「コードをコピー」を押し、Host API 9 の MOD の `mod.ts` に貼り付けます。クリップボードが使えない場合は「MOD コード」欄から手動でコピーできます。

プレビューはブラウザー内の 2D 表示です。実機のまばたき、テーマ、エフェクトのアニメーション、終了時の表示解除は再現しません。本のページ線はプレビュー用で、MOD では本を単色の四角で表示します。編集はページを開いている間だけ保持します。

デスクトップ幅とモバイル幅で操作を自動確認するには、Vite を起動したまま `web` で次を実行します。Chromium を自動検出できない環境では `CHROMIUM_PATH` に実行ファイルのパスを指定します。

```sh
STACKCHAN_SCENE_TEST_URL=http://localhost:5173/ node scene-studio/browser-check.mjs
```

PowerShell の場合は先に `$env:STACKCHAN_SCENE_TEST_URL = 'http://localhost:5173/'` を実行し、次に `node scene-studio/browser-check.mjs` を実行します。
