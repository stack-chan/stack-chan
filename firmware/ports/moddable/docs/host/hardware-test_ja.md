# 実機テストをまとめて実行する

`firmware/` で実行します。Node.js と通常のMOD書き込み環境（PATHに `esptool`）を用意します。Windowsでは `COM6` など、WSLやLinuxでは `/dev/ttyACM0` など、実際につながっているポートを指定します。サーボの動くMODを試す場合は、首や周囲に障害物がないことを確認してください。

1. [プラン例](hardware-test.md#run-a-hardware-test-plan)を `$HOME/stackchan-hardware/k151-plan.json` に保存します。レポートはビルドの削除で消えないよう、リポジトリの外に置きます。`sdk` は実機のHostが使うModdable SDKの版です。`cases` に確認内容を順番に並べ、書き込みが必要な項目だけ `xsa` でビルド済みMODを指定します。パスの基準はプランファイルです。
2. 次のコマンドを実行します。MODの上書き前に、対象のポート名を入力します。既存の書き込み処理で互換性を確かめ、MODの領域だけを書いて照合します。ホストの変更、バックアップ、復元は行いません。
3. 画面の指示に沿って確認し、合格 `p`、不合格 `f`、スキップ `s` とメモを入力します。`q` で中断しても、同じレポートから続けられます。

```sh
npm run test:hardware -- run --plan "$HOME/stackchan-hardware/k151-plan.json" --report "$HOME/stackchan-hardware/k151-run.json" --port COM6
npm run test:hardware -- run --report "$HOME/stackchan-hardware/k151-run.json"
```

Codexなどから操作する場合は、[非対話コマンドの例](hardware-test.md#drive-the-same-plan-from-codex-or-another-script)の順に `start`、`next`、必要な場合だけ `flash`、`record` を使います。最後に `status` で集計できます。書き込み成功は動作の合格とは別です。例えば、音が聴こえたか確認できなければ、合格ではなく理由付きのスキップを記録します。

書き込み中に Ctrl+C で中断した場合、未確認の書き込みとして記録が残ります。実機の状態を確認してから再試行してください。レポートと同じ場所に `.lock` が残っている場合は、実行中のランナーや `esptool` がいないことを確認したうえでロックファイルだけを削除します。
