# Avatar 部品単位の更新と CoreS3 実測

2027-01-02、CoreS3、320×240 RGB565。比較対象は[前回の Dirty Region 版](dirty-region.md)。
同じ機体で C++ と Moddable XS の変更前後をそれぞれ計測した。

## 構成

MainView の Face レイヤーに [AvatarComponents](../../../esp_idf/main/avatar_components.hpp) の
ComponentTree を合成する。描画順に Eye 2個、Mouth 1個、アニメーション用 Hand 2個、追跡用 Hand 2個。
手を非表示にしてもインデックスを固定し、前回表示していた矩形を再描画できるようにした。

- Eye は半径8と視線移動幅2から左右独立の20×20。開度・感情・視線・呼吸を追跡する。
- Mouth は描画と同じ丸め処理で幅、高さ、原点を計算する。結果が変わらなければ転送しない。
- Hand は1フレームに1回ポーズをサンプリングする。位置と88×88のスプライト番号を比較する。
  回転しても同じ絵柄に量子化される間は再描画しない。アニメーションの手の上に追跡用の手を重ねる。
- Projection が新旧の表示範囲を DirtyRegion に渡す。交差する全レイヤーを描き直すため、
  手の後ろで口が動いても手は残り、手を消すと隠れていた口が現れる。4矩形を超えると全画面を更新する。
- 両ポートの SimpleFace で使用する。XS は既存の robot.ui.setHandAnimation を使用し、追跡用ポーズは
  C++ の既存入力から供給する。XS に新しい追跡入力 API は追加していない。
  3D、他の FaceDesign、C++ の吹き出しやバッジを含む複合表示などは従来経路を維持する。

## 測定値

|描画経路|口 ms|両目 ms|clap ms|thinking ms|40ms超 / 480|最大 ms|
|---|---:|---:|---:|---:|---:|---:|
|C++ 従来|4.937|4.390|20.079|18.765|0|25.350|
|C++ 部品|4.415|4.082|7.332|1.627|0|15.317|
|XS 従来|6.171|4.911|48.081|48.004|240|53.403|
|XS 部品|5.548|4.586|9.826|3.358|0|15.972|

|描画経路|空き内部ヒープ最小 B|空きPSRAM最小 B|XS slots + chunks 観測最大 B|
|---|---:|---:|---:|
|C++ 従来|68239|8367580|対象外|
|C++ 部品|67747|8367580|対象外|
|XS 従来|356639|8122656|41576|
|XS 部品|356127|8122656|42256|

ELF の renderTask 内の FaceDamage は160→616バイト。追加の画面バッファは不要。
ヒープ値は各バッチ終了時のスナップショット。VM内の値はGCタイミング、テストコードの差も含む。
C++ はホスト、XS は比較用アプリなので、異なるポート間の空きヒープの差を UI の消費量とはみなせない。

## 条件と検証

- 口は0.1と0.8、目は1.0と0.1を交互に変更。手は40msずつ進めた同じアニメーション時刻を使用した。
  保持時間中に描画を省ける効果を含み、手が実際に移動したフレームだけの所要時間ではない。
- 各条件24回×7バッチの先頭2バッチを除外し、バッチ平均の中央値を掲載。
  JS の状態更新から screen.end、C++ のレイアウトから Frame.finish までの処理時間。待機は除外。
  旧版の手は XS が全画面、C++ が全帯を描画して BandUpdate で転送を絞る。
- PC では全画面の参照描画と部分描画を画素比較。clap、thinking、rock-paper-scissors、
  追跡用の手の追加・重なり・回転・画面端・消去、口の丸め境界も検証。
  移植前後の expression.cpp の描画出力も、4通り×360フレームを連結したハッシュで一致した。
- XS は計測終了後にのみ画面のコピーを確保し、手の移動、保持、消去を含む8条件の転送結果と
  全画面描画の一致を検証。実パネルをカメラで撮影した比較ではない。

## 実行

[環境設定](README.md) 後、firmware/ports/moddable から実行する。

```sh
npm run benchmark:shapoui:parts
npm run build:shapoui
node --test host/modules/ui/shapoui/controller.test.mjs
bash ../esp_idf/tests/shapoui.sh
python3 benchmarks/shapoui/summarize_parts.py oldpartscpp.txt partscpp.txt oldpartsxs.txt partsxs.txt
```

XS のテスト時計は parts.json を選択したときだけ有効。C++ の検証用コピーでは
renderTask の balloonFrame 宣言直後に [parts.inc](parts.inc) を include する。
旧版の C++ は移植前のソースで AVATAR_BASELINE を定義する。旧版の XS は移植前の Binding に
同じテスト時計を接続し、計測後の新しい面積検証は省く。ログは各1起動分の UIT 行を保存する。
