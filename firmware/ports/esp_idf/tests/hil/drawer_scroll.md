# CoreS3 ドロワーのスクロール計測

## PCで再現する

ESP-IDF 5.5のシェルで `firmware/ports/esp_idf` から実行する。

```sh
python prepare.py
idf.py -DIDF_TARGET=esp32s3 build
cmake -S tests/installed_mod -B build/native -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSTACKCHAN_LVGL_SOURCE="$PWD/managed_components/lvgl__lvgl"
cmake --build build/native --target installed_mod_test default_behavior_test
ctest --test-dir build/native -R 'drawer-pointer-render|drawer-choices|widget-projection|settings-pixels|startup-wifi' --output-on-failure
build/native/installed_mod_test --drawer-render
```

PCの再生は本番のLVGLポインター、ドロワーの描画、RGB565の合成を通る。2msごとに1px動く座標を仮想時間で再生し、取得と画面更新を40/40、20/40、20/20msの3通りで比較する。`pixel_updates` は実際に内容が変わった右側パネルの枚数。`oldest_coordinate_age` は前の画面更新の直後に生じた座標から次の画面更新までの経過時間を表す。描画と転送にかかる実時間は仮想時間に含まれない。

## CoreS3で比較する

1. 計測用ビルドで `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y` を有効にする。録音・再生条件、Wi-Fiの状態、ドロワーの内容を揃える。
2. ドロワーを十分にスクロールできる一覧を開く。USBコンソールに `scrol 2 0` を送信して40ms周期の記録を開始する。指でゆっくりドラッグした後に離す。3秒以内を目安に `scrol 0 0` を送り、出力をログに保存する。
3. `scrol 1 0` で20msのポーリングとパネル転送を有効にして手順2を繰り返す。2と1を交互に5回ずつ記録する。速いドラッグ、顔を表示しながら音声再生中のドラッグ、動く手を表示しながらのドラッグも同じ手順で比較する。
4. `python tests/hil/drawer_scroll_stats.py <ログ1> <ログ2>` で出力を集計する。両モードは同じLVGLポインターと描画を使う。モード2は追加の取得・転送だけを無効にする。
5. 顔と表情の一覧で末尾までドラッグする。固定の「＜」を押し、親一覧の位置が復元することを確かめる。候補を一度押し、選択が一度反映することを確かめる。短い一覧のドラッグ、横ドラッグ、領域をまたぐドラッグ、押したままの画面変更、Wi-Fiの入力と戻る操作も確かめる。

`sample_to_lcd` は座標取得後からLCD転送完了までの時間。コントローラー内部の取得待ちやパネルの走査は含まれない。`panel_only_updates` が正なら顔の周期の途中でも右側が転送されている。`coalesced` はLCD転送前に次の座標で置き換わった位置の数。SPIに余裕がないときは次の顔フレームまで転送を待つ。音声は再生中のフレーム数、アンダーラン数の最大値、出力の最大ギャップを確認する。顔FPSと最大フレーム間隔、内部ヒープとその最大空きブロックの下限は個別に比較する。音声再生の計測は再生開始前から記録する。
