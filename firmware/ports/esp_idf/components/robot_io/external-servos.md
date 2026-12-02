# 外部サーボの選択

ESP-IDF の `CONFIG_STACKCHAN_SERVO_DRIVER` は起動時に使うドライバーを選ぶ。既定の `board` では M5 ベースの CoreS3 が従来どおり `m5stackchan` を使う。ドライバーはホストの設定で選ぶ。

| 値 | ドライバーと配線 |
| --- | --- |
| `m5stackchan` | M5 ベースの PY32 電源と純正サーボ。既定のゼロ点と可動範囲を使う |
| `scservo` | FEETECH SCS のビッグエンディアン位置・時間レジスター |
| `dynamixel` | DYNAMIXEL Protocol 2.0 の電流ベース位置制御。対応するコントロールテーブルが必要 |
| `rs30x` | 双葉 RS30X。目標角は 0.1 度単位、移動時間は 10 ms 単位 |
| `pwm` | SG90 型の2本の PWM 信号。電源はサーボ側で供給する |
| `none` | 常に中立姿勢を返す無出力ドライバー |
| `preferences` | NVS の `driver` ドメインの文字列 `type` を使用。未設定ならボード既定値を使う |

外部 UART ドライバーはボードのサーボ用 UART と TX/RX ピンを使う。M5 ベースでは UART1、TX GPIO6、RX GPIO7、Takao ベースでは UART1、TX GPIO2、RX GPIO1。サーボ側の給電と適合する半二重回路が必要。NVS の整数 `port`、`transmit`、`receive`、`panId`、`tiltId`、`baudrate`、`timeoutMs` で配線・ID・速度を指定できる。既定 ID はパン 1、チルト 2。既定の通信速度は RS30X が 115200 bps、ほかの UART ドライバーは 1000000 bps。

PWM ドライバーは既定でパン GPIO5、チルト GPIO2 を使う。`pwmPan`、`pwmTilt` で変更できる。角度補正は `offsetPan` と `offsetTilt` の整数度で指定する。PWM は LEDC の低速タイマー 3 とチャネル 6・7 を使用する。MOD の終了時に PWM 信号を停止する。

MOD は `ctx.motion.setTorque`、`setPose`、`getPose` を使う。回転はラジアン、時間は秒。DYNAMIXEL ではトルクを有効にするとモード 5 を設定し、125 ms 周期で目標位置と電流を更新する。SCServo と RS30X はデバイスから位置を読み取る。SG90 は指令した補間姿勢を返す。

`tests/verify.py` は模擬 UART、レジスター、PWM デューティー、角度と時間の変換を検証する。外部サーボでの配線、実角度、電流は実機未確認。
