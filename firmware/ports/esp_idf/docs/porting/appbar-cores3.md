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
顔の実験ブランチは不要。PC では `tests/installed_mod` をビルドし、
`widget-projection`、`animation-timeline`、`settings-pixels` を実行する。

AppBar、Drawer、アプリ一覧は `DrawerSnapshot` から転送用バンドに直接描く。Drawer 専用の
160 × 240 × 2 バイトの PSRAM バッファは廃止した。実機で上表を再生するときは、
`ui-panel` の `overlay=1` が Drawer 表示中を示す。サブメニューではスクロール後も
見出しと戻るアイコンが固定されることを確認する。

設定と MOD の画面では、親から順に各ノードの位置とクリップ範囲を求める。
描画は子を手前に重ね、タッチは手前から同じ範囲を調べる。座標の原点は画面本体の左上で、
全画面表示以外は LCD 転送時に AppBar の 44 px を加える。移動前後の領域をまとめて再描画する。

文字は k8x12、設定用の字形、Drawer 用の字形を使い、連続した画素を ShapoGFX で塗る。
キーボードは表示と入力でキーの矩形を共有する。USB 承認とパスワード確定の通知は
LCD の `endWrite()` 後に行う。タイムラインは各区間の開始値と経過時間から計算する。
LVGL のライブラリとヘッダーは不要。ShapoGFX のフォント互換機能も無効にしている。
