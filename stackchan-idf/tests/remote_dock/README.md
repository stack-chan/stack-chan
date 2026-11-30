# USB Dock のタスク表示

比較元は `feat/mod-hand-prop-gestures` の `c8fc50f1` にある `firmware/host/app/docks/android-usb-audio/presentation.ts`。原版の `UsbTaskStatusBadge('running')` を XS/Piu の 320×240 画面に載せ、右端から 40 px、上端から 8 px の 28×28 px を RGB565 で採取した。16×16 px の青いインジケーターが 250 ms ごとに次の絵へ進む。

| 原版の表示開始からの時間 | XS/Piu の CRC32 | COM6 の LCD 転送領域 | COM12 の LCD 転送領域 |
|---|---|---|---|
| 0〜249 ms | `ffe7d4e1` | `ffe7d4e1` | `ffe7d4e1` |
| 250〜499 ms | `e791df9f` | `e791df9f` | `e791df9f` |
| 500〜749 ms | `20903da5` | `20903da5` | `20903da5` |
| 750〜999 ms | `a8a109f9` | `a8a109f9` | `a8a109f9` |

ネイティブ試験は各区間の先頭と末尾、32 bit 時刻の周回、非表示時の背景の保持、再表示時の先頭フレームを確認する。USB プロトコルの試験は会話応答の途中に別ストリームの分割タスク通知を差し込み、状態値が不正な通知を無視することと、切断時に状態が idle に戻ることも検査する。

通常の `codex_voice.scmod` を wasm3 で起動し、USB の取得が busy の場合と、開始・停止要求が I/O エラーになる場合の吹き出しを確認した。失敗した操作と原因を2行で表示する。開始に失敗すると Drawer のトグルがオフになり、停止に失敗するとオンを保つ。後続の要求が成功すると吹き出しが消える。[通常 MOD の操作試験](../../packages/codex_voice/control_test.cpp)

COM6 と COM12 をそれぞれ PC に USB 接続し、同じホスト（SHA-256 `109637bbadb70398a034d66e68df71ebf0df3d5cfd900600d0a1cd2ecb6e0d88`）と専用の試験 MOD を使用した。開始要求を受けた PC が `task.status` の running と `requestId: "task-1"` を2分割して返した。両機でセッション終了後に USB コンソールから4件の転送領域の CRC と、現在フレームが非表示であることを読み出した。上表の時間はネイティブ試験で検査した描画時刻であり、実機の LCD 転送間隔は記録していない。[実機試験](device.py)

試験後は factory、両 MOD スロット、NVS、phy_init、音声辞書を試験前のハッシュと照合した。COM6 は標準 MOD の世代12、COM12 は会話 MOD の世代47で起動した。
