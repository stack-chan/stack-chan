# DYNAMIXEL example

この MOD は外部 DYNAMIXEL ドライバーに設定された ID 1 と 2 を使う。起動時に両軸を電流ベース位置制御に設定し、プロファイル設定、トルク投入、目標位置 0 の書き込みを順に行う。1 秒おきに左右の LED を切り替え、現在位置から目標電流を求める。3 回ごとに目標位置を更新する。

元例の `onLaunch` は `false` を返す。Moddable ホストはそこでコンテキストの作成を終了するので、ソース上のボタン A のハンドラーは通常起動では登録されない。C++ MOD はホストの通常のローダーから起動し、コンテキスト作成時にタイマーを予約する。

通信速度を変更する独立した関数は [change_baudrate.hpp](change_baudrate.hpp) にある。起動処理はこの関数を呼ばない。

## UART の比較

リポジトリルートから次のコマンドを実行すると、元の JavaScript と TypeScript ドライバーが送ったフレームと、仮想サーボの応答が対で出力される。

```sh
node --experimental-vm-modules stackchan-idf/packages/examples/dynamixel/original_uart.cjs
node --experimental-vm-modules stackchan-idf/packages/examples/dynamixel/original_uart.cjs --baud
```

`tests/installed_mod` の CTest は独立した WASM MOD をロードし、実際のレジスタ・パケット変換を通した送信バイトをこの記録と照合する。通常起動と 3 回の更新で 34 フレーム、通信速度変更を明示的に呼んだ場合は 4 フレーム。2 台目のトルク投入で ACK を失う場合には、初期化失敗後の資源解放で両軸へトルク解除を送る。実サーボの挙動は別途確認が必要。
