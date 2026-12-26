# 画面タップでSceneを切り替える

CoreS3の顔を押すたびにウインク、拍手、本を読んでひらめく、ギターの順に再生します。途中でタップすると次へ進み、最後まで再生すると元の表情に戻ります。頭部LEDが利用可能な場合は拍手とギターに合わせて光ります。ひらめきの短い効果音は音声出力を確保できた場合に鳴ります。首のモーターは使いません。

リポジトリのルートで次のコマンドを実行します。

```sh
python firmware/ports/esp_idf/tools/mod.py build --std c++20 firmware/packages/probes/scene_tap/mod.cpp -o scene-tap.scmod
```

対応するC++ホストを入れた機体にインストールすると、次の起動からこのMODが動作します。ポート名を実機に合わせてください。

```sh
python firmware/ports/esp_idf/tools/mod.py install scene-tap.scmod --port COM12
```

[Scene SDK](../../../ports/esp_idf/docs/scene-events.md) の `Scene::start(plan, track)` で手・道具・表情と顔の3D移動を同じ時刻に開始します。ホストが時刻を進め、MODはマーカーで片目を閉じたり開いたりします。終了通知のIDを照合するため、直前のシーンから遅れて届いた通知は新しい動作を中断しません。

PCではホスト試験のビルド後に `ctest --test-dir firmware/ports/esp_idf/build/native -R installed-scene-tap --output-on-failure` で、WASMのタップ入力、一巡、姿勢の解除と音声出力の解放を確認できます。
