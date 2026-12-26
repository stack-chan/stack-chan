# CoreS3 の3D顔

C++ ホストの simple 顔は3Dで起動する。1本指のドラッグで回転、2本指の間隔または上下移動で拡大縮小、ダブルタップで正面に戻る。手を動かすときは手の上からドラッグする。道具を握る手は道具に追従する。

右上のメニューから Drawer を開き、末尾の **3D Avatar** を選ぶ。

- **Classic face** で従来表示に戻る。**3D face** で道具や手を消して3D顔に戻る。
- **Hands demo** は両手と顔を自動で動かす。Clap、Think、Janken、Free hands は手の動作を個別に選ぶ。
- **Auto play** は表情6種類と道具14種類を各2.4秒で繰り返す。別の項目を選ぶと止まる。
- 個別の動作を再選択すると先頭からやり直す。選択は保存しない。

カスタムアバターと simple 以外の顔デザインは従来の描画を優先する。音声再生中の口の開きはホストの値に従う。MOD の手、道具、エフェクトの既存 API は従来の描画を重ねる。Drawer の3D動作を選んだまま同じ種類の MOD 表示を使うと両方が見えるため、その場合は 3D face を選ぶ。

## 描画経路

描画タスクは Drawer の選択と表情のスナップショットを1フレームに一度渡す。正面の輪郭は画素中心で塗り、回転中は ShapoGFX の三角形で描く。顔は320×240、道具と手は中央240×240に配置する。手と道具は CoreP4X デモと同じ480×480の座標で合成する。左右の40ピクセルは元の顔を保持する。LCD への転送と UI の合成には既存の30行単位の処理を使う。

正面表示では顔用の領域だけを確保する。回転や手の表示で初めて追加領域を確保し、三角形描画の作業領域を道具の合成に再利用する。Classic face で両方を解放する。PSRAM を確保できない場合は従来の顔で描画し、次の選択時に再試行する。

## CoreS3 の LCD 転送

[描画タスク](../main/stackchan_mod.cpp)は ShapoGFX で顔やウィジェットを描き、変更のある矩形を [LCD 転送処理](../main/cores3_lcd.cpp)に渡す。
転送処理は [LovyanHAL v2 の StripSession](https://github.com/lovyan03/LovyanHAL/blob/1991959ad58d0d6f9873b172175873d53ba5d1c0/src/lhal/v2/hal/display/strip_session.hpp) から最大10行のバッファを借り、RGB565 を上位バイトから送る順にコピーする。バッファは3面あり、送信中も次の帯を描ける。描画元のバイト順は変わらない。最後の転送が完了してから、表示完了を通知する。

[CoreS3 の回路図](https://m5stack.oss-cn-shenzhen.aliyuncs.com/resource/docs/datasheet/core/K128%20CoreS3/Sch_M5_CoreS3_v1.0.pdf#page=1)のとおり、LCD の D/C と SD カードの MISO は GPIO35 を共有する。
[ESP-IDF の SPI 共用手順](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/api-reference/peripherals/sdspi_share.html)に従い、起動時は液晶を使う前に SD へ CMD0 を送る。
描画中は最初の転送から最終転送の完了まで `board::spiBus()` を保持する。[SD アクセス](../target/stackchan_sd_card.cpp)も同じロックを取り、GPIO35 を入力に切り替える。タッチ、電源管理、センサーは独立した I²C を使える。

### オレンジ機での計測

CoreS3、M5Base、ESP-IDF 5.5.2、ShapoGFX v1.32.0 で測定した。`CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`、`CONFIG_STACKCHAN_SERVO_DRIVER="none"` を設定する。
起動ログの `LovyanHAL CoreS3 RGB565 SPI pipeline` と MOD の ready を確認し、USB シリアルから `bench 1 0` ～ `bench 5 0` を順に送る。各モードで `proof 0 0` を1回送り、最初の約2秒の集計を除外する。続く5回の `avbench` の各行から `n × 1,000,000 / us` で fps を求めた。終了時は `bench 0 0` に戻す。

| モード | 中央値 (fps) | 最小〜最大 (fps) | 計測フレーム数 |
| --- | ---: | ---: | ---: |
| 1 従来顔 | 25.00 | 24.95〜25.06 | 252 |
| 2 3D 正面 | 25.00 | 24.94〜25.05 | 253 |
| 3 回転 | 20.71 | 20.36〜21.00 | 210 |
| 4 考える | 19.87 | 17.26〜20.00 | 193 |
| 5 ギター | 13.19 | 13.13〜13.42 | 135 |

これは描画、LCD 転送、フレーム間の待機を含むホストの実測値。モード2〜5では計791フレームすべてが3D描画だった。USB からドラッグと Drawer の開閉を入力し、`panel 0 0` で転送元の38,400画素と `overlay=1` を確認した。画面の目視、指での操作、SD カードからの読出しは未確認。

別の単独試験では、同じアニメーションを320×240で全画面描画し、30行ごとに待つ場合と最後に一度だけ待つ場合を交互に比較した。初回を除く12フレームの平均所要時間を各条件5回計測した。中央値は「考える」で75.46 ms から53.95 ms、「ギター」で88.47 ms から66.99 ms に短縮した。全試行で描画元の CRC32 はシーンごとに一致した。この試験には CRC の計算時間が含まれ、通常ホストのフレーム間待機は含まれない。

## 再現手順

ホストのビルドは [README](../README.md) に従う。PCでは Python 3、C++20 対応の g++、FFmpeg を用意する。prepare.py で取得した ShapoGFX を使う。別のチェックアウトを指定する場合は STACKCHAN_SHAPOGFX_SOURCE に shapo-gfx.rev と同じリビジョンのディレクトリを設定する。

```sh
cd firmware/ports/esp_idf
python3 tests/avatar3d.py /tmp/avatar.raw bench
ffmpeg -f rawvideo -pixel_format rgb565le -video_size 320x240 -framerate 25 -i /tmp/avatar.raw -vcodec libx264 -crf 13 -pix_fmt yuv420p /tmp/avatar.mp4
```

引数なしで動作テストだけを実行できる。動画は Drawer から Auto play を選び、最初の表情6種類を除いた道具14種類の描画結果を使う。bench は従来顔（-1）、3D正面（4）、考える（1）、拍手（0）、ギター（14）、DJ（17）、Drawerを重ねたDJ（-2）を各60フレームずつ5回計測する。PC上での描画と画素数の集計を含む。LCD 転送や実機のフレームレートは測定しない。

[CoreP4X 用の独立デモ](../examples/avatar3d/README.md) は別の ESP-IDF アプリ。CoreS3 ホストの起動処理、MOD、通信機能は含まない。
