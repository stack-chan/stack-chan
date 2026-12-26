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

顔とウィジェットの描画結果を [LovyanHAL v2](https://github.com/lovyan03/LovyanHAL/tree/1991959ad58d0d6f9873b172175873d53ba5d1c0) の `EspLcdDisplay` に渡す。
[cores3_lcd.cpp](../main/cores3_lcd.cpp) は ILI9342 の転送範囲を指定し、ESP-IDF の `esp_lcd` で RGB565 を上位バイトから送る。
転送が終わるまでバッファを保持し、元のバイト順に戻してから描画側に返す。

M5Unified が初期化した SPI2 を再利用する。LCD の D/C と SD カードの MISO は GPIO35 を共有するので、
LCD 転送と SD アクセスは `board::peripheralBus()` で排他する。パネルの初期化とタッチ入力には引き続き M5GFX を使う。

### CoreS3 での転送方式の比較

ESP-IDF 5.5.2、ShapoGFX v1.32.0、`CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`、`CONFIG_STACKCHAN_SERVO_DRIVER="none"` で計測した。
simple 顔で起動し、USB シリアルから `bench 1 0` ～ `bench 5 0` を順に送る。各モードで `proof 0 0` を1回送り、
最初の約2秒の `avbench` 集計から fps を求めた。終了時は `bench 0 0` に戻す。

| モード | M5GFX (6c862b62f) | LovyanHAL v2 |
| --- | ---: | ---: |
| 1 従来顔 | 24.96 | 24.82 |
| 2 3D 正面 | 24.70 | 24.62 |
| 3 回転 | 20.27 | 19.47 |
| 4 考える | 19.44 | 16.44 |
| 5 ギター | 13.28 | 12.00 |

各条件1回の参考値。描画と LCD 転送を含み、SPI 単体の速度は測定していない。
LovyanHAL ではモード2〜5の全147フレームで3D描画が有効だった。
Drawer の開閉と `panel 0 0` の転送元バッファ（38,400画素、`overlay=1`）を確認した。
液晶の目視確認と SD カードとの同時利用は未検証。

## 再現手順

ホストのビルドは [README](../README.md) に従う。PCでは Python 3、C++20 対応の g++、FFmpeg を用意する。prepare.py で取得した ShapoGFX を使う。別のチェックアウトを指定する場合は STACKCHAN_SHAPOGFX_SOURCE に shapo-gfx.rev と同じリビジョンのディレクトリを設定する。

```sh
cd firmware/ports/esp_idf
python3 tests/avatar3d.py /tmp/avatar.raw bench
ffmpeg -f rawvideo -pixel_format rgb565le -video_size 320x240 -framerate 25 -i /tmp/avatar.raw -vcodec libx264 -crf 13 -pix_fmt yuv420p /tmp/avatar.mp4
```

引数なしで動作テストだけを実行できる。動画は Drawer から Auto play を選び、最初の表情6種類を除いた道具14種類の描画結果を使う。bench は従来顔（-1）、3D正面（4）、考える（1）、拍手（0）、ギター（14）、DJ（17）、Drawerを重ねたDJ（-2）を各60フレームずつ5回計測する。PC上での描画と画素数の集計を含む。LCD 転送や実機のフレームレートは測定しない。

[CoreP4X 用の独立デモ](../examples/avatar3d/README.md) は別の ESP-IDF アプリ。CoreS3 ホストの起動処理、MOD、通信機能は含まない。
