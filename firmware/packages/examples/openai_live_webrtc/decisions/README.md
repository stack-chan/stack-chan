# WebRTC Decisions と Scene の動作確認

CoreS3 のホストと下記の MOD を組み合わせる。通常の openai_live_webrtc/mod.cpp には反応処理を含めていない。
firmware/ports/esp_idf からビルドする。

```sh
python3 tools/mod.py build ../../packages/examples/openai_live_webrtc/decisions/mod.cpp -o build/live-decisions.scmod
```

Drawer の「OpenAI 会話」を開始する。入力・応答の文字起こしに対する decision.event から表情、首、手を選ぶ。
任意の関数呼び出しは行わず、許可した選択肢を MOD が動作に変換する。
「合格したよ、拍手して」「本を読んでみせて」「写真を撮るポーズをして」などを、一つずつ動作が終わってから試す。
モデルの選択によっては動作しない。

- 表情は通常、笑顔、悲しい、心配。口の開閉は音声に追従する。
- 首はうなずきのみ。現在姿勢を取得できたときに上下 0.09 rad 動かし、復帰後に一時制御を解放する。
- 手は拍手、考える、じゃんけん。道具は本、ギター、マグカップ、カメラ。
- 3D 表示では対応する手と道具を立体描画する。従来顔では従来の描画を使う。

## C++ MOD の Scene API

stackchan/scene.hpp の scene::play(plan) で MOD ごとに 1 本のタイムラインを開始し、scene::poll() で期限を迎えたアクション番号を受け取る。
時刻はホスト側の単調時計で管理する。アクションの実行と終了時の復元は MOD が担当する。
有効な新しいプランは前のプランを置き換える。scene::stop() は未実行のイベントを破棄する。
最大 30 秒、8 イベント。オフセットは昇順で終了時刻未満。next_ms が負なら終了。

## 3D キーフレーム

scene_pose/mod.cpp は起動とタップで 1.6 秒の動作を再生する。
scene::animate(sc_animation) は同じ開始時刻でイベントと最大 8 点の姿勢を再生する。
先頭は 0 ms、以降は単調増加。最後の姿勢は期限まで保持し、停止・期限切れで通常描画に戻る。
次の play または animate は前の動作を置き換える。表情・道具・エフェクトは poll で得た番号に応じて MOD で開始・解除する。

顔の x/y/z はモデル座標の相対移動、scale は倍率（通常 1）。角度はラジアン。
hands_mask の下位 2 ビットは左・右の順。指定した手だけを上書きする。
手の中心は 320×240 画面座標。curl は親指から順に 4 本分、0 が伸び、1 が曲げ。
