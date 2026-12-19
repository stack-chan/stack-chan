# COM12 での AppBar・MiniApp 操作試験

2026-11-30、CoreS3 に会話 MOD の世代 19 をインストールした。会話 MOD は起動時に「会話情報」をミニアプリとして、「会話を開始」を DrawerMenu の項目として登録する。

検証用ホストは `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y` でビルドした。USB から送ったタップ座標を物理タッチと共通の押下・解放処理に渡した。次の各操作は、前の画面について LCD への最終行の転送が完了したというログを待ってから行った。

| 操作 | LCD 転送完了時に確認した状態 |
|---|---|
| 顔の中央付近をタップ | 隠れていた AppBar が現れた |
| 右端のメニューをタップ | 顔の上に DrawerMenu が開いた |
| DrawerMenu の外側をタップ | DrawerMenu が閉じ、AppBar が残った |
| 右から2番目のボタンをタップ | アプリ一覧が開き、登録件数は1件だった |
| 先頭の「会話情報」をタップ | MOD の生成コールバックが表示を設定し、`conversation-info` の本文が「会話回数: 0」になった |
| 左上の戻るボタンをタップ | 顔画面に戻り、実行中のアプリが0件になった |

ESP-IDF の Python 環境で次のコマンドを実行すると、端末を再起動して同じ座標と表示状態を検証する。

```sh
python tests/hil/appbar_cores3.py --port COM12
```

検証用ホストバイナリの SHA-256 は `150a70cba934afc841f6e0a7bdc4a23108aa33a1c33042e2b8815d75a2baf401`。インストールした会話 MOD の配布ファイルは `0d4b6b926a220f988091371566f5a4ce3857d2a8d2eca58840013704a8ea336d`。

## ShapoGFX への移行後の再確認

`prepare.py` は `shapo-gfx.rev` の版を取得する。既存のチェックアウトを使う場合は、
準備と CMake の両方で環境変数 `STACKCHAN_SHAPOGFX_SOURCE` にその絶対パスを指定する。
顔の実験ブランチは不要。PC の `tests/installed_mod` でも同じ変数と
`STACKCHAN_LVGL_SOURCE` を指定し、`widget-projection` と `settings-pixels` を実行する。

AppBar と Drawer は `DrawerSnapshot` から転送用バンドに直接描く。Drawer を開くときに
確保していた 160 × 240 × 2 バイトの PSRAM バッファと専用 LVGL display は廃止した。
実機で上表を再生するときは、`ui-panel` の `overlay=1` が Drawer 表示中を示す。
サブメニューではスクロール後も見出しと戻るアイコンが固定されることを確認する。

スプラッシュ、設定、アプリ一覧、Wi-Fi 入力では、LVGL 9.6 のレイアウトと入力判定を維持する。
`Display::draw` の同期更新中に ShapoGFX が不透明な矩形と既存の二値フォントを描画する。
グラデーション、半透明、代替フォントを含むラベルなどは LVGL のソフトウェア描画に任せる。
ShapoGFX の LVGL フォント互換機能は無効にしている。LVGL 更新時は描画タスクと
グリフの内部構造、キーボードのボタン領域、タイムラインの互換性を確認する。
USB 承認とパスワード確定の通知は LCD の `endWrite()` 後に行う。
