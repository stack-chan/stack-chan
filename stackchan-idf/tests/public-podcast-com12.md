# COM12 で公開 Podcast 第53回を確認する手順

公開RSS、第53回の画像、スピーカー出音、停止を2026年12月2日にCOM12で確認した。元のファームウェアと設定への復元照合は未実施。以下は再実行手順。保存済みWi-Fiで公開配信に到達できる場合は、その設定を使用する。

## 2026年12月2日のCOM12実測

ホストはサーボドライバーを `none` にした `d2f672c5`、試験MODは `0d0b77e9` を `mod_a` 世代48で配置した。生の `.scmod` のSHA-256は `59c4fdd750806ab306e43c0b81ad9d440cf424a8e575ebdcf42ddf0d283d1312`。配置後に照合した世代48のパッケージは `9625c0bdcf3b9169aeac876950441c45a699c73f98b09c2011650ec40dee2a30`。既存の6領域の退避を照合し、修正版の配置では `mod_a` を書き込み、他の5領域は起動前に一致した。

保存済みWi-Fiで公開RSSを読み、第53回を選んだ。LCDの番組画像はPCで取得した画像とRGB565の8点で一致した。08:09:11 JSTの再生操作を受理し、停止ボタンが有効になった。現地でスピーカーから音が聞こえたことを確認した。再生操作から22.680秒で停止ボタンが無効になり、再生ボタンが有効な画面に戻った。この経過時間は操作から停止画面の確認まで。可聴時間、音質、PCMカウンター、アンダーランは測定していない。

シリアルは停止画面で閉じた。元の6領域の読み戻し照合、元の `mod_b` 世代47の起動、Wi-Fiと音声辞書の確認は残っている。

## PC で対象を固定する

対象は単体 Podcast、既定の ugo Robotics Radio、第53回「Cross Talk：１周年記念｜ugo Robotics Radioの1年振り返り回」、GUID は `dbcec964-3f76-4445-b8d8-0476d2bf9103`。リポジトリのルートで実行する。

```sh
python3 stackchan-idf/tests/test_public_podcast.py
python3 stackchan-idf/tests/public_podcast.py --guid dbcec964-3f76-4445-b8d8-0476d2bf9103
cd stackchan-idf
python3 tools/mod.py build packages/podcast/mod.cpp packages/podcast/xml/yxml.c -o build/public-podcast.scmod
```

PC の出力と [保存した実測](public-podcast-result.json) の番組・GUID・回タイトルを照合する。番組側で配信を終了した、あるいは実機の一覧（最大20件）から消えた場合は対象回を未確認として記録する。公開 URL を使う通常 MOD を用意し、ホスト、MOD、検証コミットの SHA を記録する。

## 書き込み前に個体と復元元を確認する

1. 首への指令を禁止する運用の下、Dot が元 MOD の起動を含めて安全を確認し、機材を割り当ててから開始する。診断ホストとプロビジョニングに使う全イメージの設定・起動経路を確認する。診断ホストのビルドと対の sdkconfig.json で STACKCHAN_SERVO_DRIVER が none、STACKCHAN_TEST_TOUCH_CONSOLE が true であることを確認する。単体エントリは registerPlayers(ctx, false) で、試験用入力は Podcast 画面操作だけとする。首・トルク・見回しの操作は行わない。
2. Windows ホットスポットの元のオン・オフ、共有元、帯域、SSID とプロファイルをローカルに退避する。COM12 の元 MOD、slot・generation、元 Wi-Fi の設定と接続状態、辞書の識別情報を記録する。鍵や資格情報は公開ログに含めない。
3. [既存の保全処理](mimic_pair_hil/run.py) を使う。COM12 の device_lock を取り、layout で以前の同一個体の記録と chip・partition table を照合する。snapshot で今回専用の DPAPI 退避を作る。factory、mod_a、mod_b、nvs、phy_init、voice_dict の6領域で復号照合と SHA-256 の記録を確認し、退避先を控える。元の会話 MOD の選択情報も照合する。相違があれば書き込み前に中止する。

## 公開配信と実機出力を記録する

1. 保存済みWi-Fiを使う。別回線が必要な場合は、割り当てられた一時ホットスポットを使う。保全処理の install で診断ホストと上記 public-podcast.scmod だけを導入する。試験 slot・generation での起動と Wi-Fi 接続を確認する。
2. AppBar から Podcast を開く。「番組」で ugo Robotics Radio、「エピソード」で第53回のタイトルを選ぶ。先頭行の位置に依存しない。一覧のタイトルと選択後の LCD を撮影する。PC で取得した同じ回の画像と、プレーヤーの64×64枠の図柄・色を照合し、読み込み後の写真を保存する。空白、代替アイコン、別の回の画像は不合格。
3. 実機の再生ボタンを押し、約10秒の発話を実機スピーカー付近で録音する。PC で同じ回の冒頭を聴き、内容を照合する。停止後、[音声リースの測定方法](podcast_radio_cores3.py) に従って対象区間の投入サンプル数、出力フレーム数、ピーク、アンダーランを記録する。最初の3値が正であることと、録音で同じ回を識別できることを確認する。端末時刻を写真・録音・シリアル記録に対応付ける。

## 成否にかかわらず復元する

一時ホットスポットのコンテキストを終了して元のプロファイルに戻す。今回の退避先を使って復元する。中断後は同一個体と退避先を再照合してから、stackchan-idf で次を実行する。

```powershell
python tests/miniapps_acceptance_cores3.py restore $Snapshot --port COM12
```

$Snapshot は今回の record.json と6個の .dpapi を含むディレクトリ。復元コマンドは各領域を読み戻して SHA-256 を照合し、元の slot・generation の起動を確認する。元の会話 MOD の ready、元 Wi-Fi 設定・接続状態、音声辞書のハッシュと読み込み状態、Windows 側ホットスポットの元の設定・オンオフを試験前記録と照合する。6領域それぞれの一致、元起動と各設定の照合結果、証跡への参照を記録して機材を返す。個体識別情報、退避本体、シリアル生ログ、写真・録音は管理されたローカル保存先に置く。
