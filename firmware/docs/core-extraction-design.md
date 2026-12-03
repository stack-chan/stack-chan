# `firmware/core/` 切り出し設計（PR #859 以降）

この文書は、PR #859（`codex/stackchan-core-layout`）で確定した `firmware/` レイアウトを起点に、`firmware/core/` へ切り出す共通ロジックの境界、Scene 単位の制御ポリシー、AVDS への顔統一、および Mini App の共通契約を定義する。

## 1. 前提方針

1. **起動・設定と `default_behavior` の分離。** 起動画面と設定画面はホスト組み込み機能として提供し、`default_behavior` は他の MOD と同格の 1 ゲスト MOD として扱う。設定変更を許可しない配布構成では、MOD が設定画面を呼び出さないことで制御する。
2. **WASM（`SCM1`・A/B スロット）の標準化。** OTA 時の安全なロールバックを前提に、独立配布 MOD の正準形式を WASM（`SCM1`）とする。Moddable ポートは `ports/moddable/host/core/*.manifest.json` 経由で `firmware/core/` の純粋 C 実装を共有する。
3. **顔描画の AVDS 統一。** 顔表現はポート非依存の相互運用フォーマットとして `core/expression/avds/` へ統一する。非 AVDS 組み込み顔（`face_design.cpp`、Piu 組み込み顔）の新規共通化は行わない。
4. **Mini App の契約統一。** メタデータ検証、ライフサイクル、および終了時のバックグラウンド音声継続ポリシーを両ポート共通の契約として `core/` に定義する。
5. **C 境界の標準契約（Variant A）。** 新規の `core/` モジュールは固定長 POD 構造体と同期 `step()` 関数の純粋 C11 API（C++20 互換）で提供する。Moddable XS からは `ArrayBuffer` 渡しで呼び出し、ティックあたりの JS ヒープ確保をゼロにする。

## 2. 8 領域の責務境界

| 領域 | `firmware/core/` に置くもの | `abi/`・`runtime/`・`ports/` に残すもの | 切り出さない理由 |
| --- | --- | --- | --- |
| **ABI 契約** | なし（純粋計算は各ドメインに置く） | `abi/include/stackchan/*.h`、`runtime/installed_mod.cpp`、`sdk/` の `ModScope<N>`、`ports/moddable/host/app/owned-resources.ts` | 同期 LIFO の `ModScope` と非同期 FIFO Promise の `OwnedResources` は実行モデルが異なる。 |
| **顔描画** | `core/expression/avds/`、まばたき・呼吸・サッカードの時間発展計算 | AVDS の各描画アダプタ（`avatar.cpp`、`native.c`）、RGB565・Piu 描画、アセット読込 | 組み込み顔は AVDS 移行で統一する。非 AVDS 実装の共通化は二重投資になる。 |
| **会話 I/F** | `core/conversation/turn`、`remote_session`、`approval_queue`、`approval_text`（文言注入式）、`usb_caption`、`usb_mouth`、PCM レベル計算 | `sdk/` の `CascadedConversation`・`live`、`ports/esp_idf/components/{voice,live_peer}/`、`ports/moddable/host/modules/voice/` | JS の `Promise`/`AbortSignal` 合成と wasm3 の固定バッファ同期ポーリングは構造が異なる。 |
| **モーション・表情・手・エフェクト・Scene** | `core/motion/neck_trajectory`、`core/motion/gaze`、Scene 単位の資源調停（下記第 3 節）、手ジェスチャー補間 | `stackchan_timelines.cpp`（LVGL 9.6）、Piu `Timeline`、`emoticon.ts`、サーボドライバ | LVGL タイムラインと Piu `Timeline`、焼き込み表と動的パーティクルは描画パイプラインが異なる。 |
| **入力・ルールベースビヘイビア** | `core/input/gestures`（タッチパネル・IMU 認識器、ジャイロシェイク既定 OFF、`reset()` つき） | ハードウェアポーリング（Si12T・IMU）、`packages/default_behavior/` の具体的な振る舞い | 特定 MOD の制御ポリシーは `core/` へ漏らさず、Scene ポリシーとゲスト MOD 側で表現する。 |
| **標準設定 UI** | `timezone`、`volume`（ボード既定値は外から注入）、Wi-Fi 一覧の重複除去・ソート・RSSI バー・SSID 省略 | NVS・BLE 永続化、`WifiSetup`（スキャン中キャンセルあり）、LVGL・Piu 画面 | wasm3 向け段階ビルド状態機械（`view.schedule(1)`）は Piu に不要。 |
| **MOD ランチャー** | `core/mod/package`、`core/mod/install`（A/B スロット選択・書込検証の純粋状態機械） | `runtime/mod_slots`（wasm3 `Module` 結合）、`mod_loader.cpp`、SD・Flash I/O、起動画面 UI | `mod_slots` は wasm3 `Module` に依存するため `runtime/` に留める。 |
| **Mini App** | メタデータ検証・正規化ソート・バックグラウンド継続ポリシー契約（下記第 5 節） | `SC_MINI_APP_*` ABI、`mini_canvas.cpp`、LVGL ランチャー、XS `Compartment` サンドボックス | 保持モード Piu ツリーと即時モード ABI キャンバスは描画モデルが異なる。 |

## 3. Scene 単位の制御ポリシー設計

`default_behavior` を含むすべての MOD は、特定機能名（「なで操作」「見回し」「サーボテスト」）ではなく **Scene** と **資源チャンネル** の組み合わせで動作を宣言する。`core/` は Scene の意味を一切知らず、以下の調停規則だけを純粋 C 状態機械として評価する。

### 3.1 資源チャンネル（Resource Mask）

1 つの Scene が要求できる資源をビットマスクで表現する。

- `SC_RES_NECK`（首の目標姿勢とトルク）
- `SC_RES_EXPRESSION`（表情・感情・視線・口パク）
- `SC_RES_HANDS`（左右の手と小物）
- `SC_RES_EFFECT`（エモーティコン・音符などのオーバーレイ）
- `SC_RES_LIGHT`（LED 発光）

### 3.2 優先度レーン（Priority Lane）

各 Scene は 4 段階のいずれかのレーンに属する。上位レーンは下位レーンの重複チャンネルを一時的に上書きし、終了時に下位レーンへ自動復帰する。

| レーン | 値 | 用途の例（MOD 側の割り当て） | 下位レーンへの扱い |
| --- | --- | --- | --- |
| `SC_LANE_IDLE` | 0 | 待機状態、アイドル時の自動見回し（`lookAround`） | 最下位。上位があれば該当チャンネルを譲る。 |
| `SC_LANE_ACTIVITY` | 1 | 会話ターン中の口パク・うなずき、メディア再生中演出 | `IDLE` を上書きする。 |
| `SC_LANE_REACTION` | 2 | タッチ・なで・シェイク等の一時反応シーン（タイムアウトつき） | `IDLE` と `ACTIVITY` を一時上書きし、終了後に元レーンへ復帰する。 |
| `SC_LANE_EXCLUSIVE` | 3 | サーボ校正・サーボテスト・安全停止・システム設定中 | 下位レーンからの割り込みを拒否する。 |

### 3.3 競合解決と復帰の不変条件

1. **チャンネル単位の部分上書き。** `REACTION` が `SC_RES_EXPRESSION` のみを要求した場合、`ACTIVITY` の `SC_RES_NECK` は中断されない。
2. **同一レーン内の競合ポリシー。** 各 Scene は `SC_POLICY_REPLACE`（最新が勝つ）または `SC_POLICY_REJECT`（既存完了まで新規を無視）を選択する。
3. **明示トークンと世代による失効。** すべての Scene 起動は単調増加する `scene_id` を返す。終了・キャンセル・MOD アンロード時は該当 `scene_id` または所有者 ID を一括除去し、古いタイマー通知を無視する。
4. **トルク保護。** `SC_LANE_EXCLUSIVE` または `explicit_torque` が有効な間、`SC_LANE_IDLE` からの自動トルク解放（`SC_GAZE_ACT_RELEASE_TORQUE`）は発行しない。

### 3.4 時刻・キーフレーム・出力ビュー・回転モード

`firmware/core/scene/scene.{h,c}` は、Scene の資源調停とトラック単位のタイムライン評価を単一の純粋 C11 状態機械（`struct sc_scene_engine`、ヒープ確保なし・固定長 POD）として提供する。

- **セグメント定義（`struct sc_track_segment`）。** 各トラック（`track_id` `0..SC_SCENE_MAX_TRACKS-1`）は、非重複・単調増加な区間列（`offset_ms`、`duration_ms`、`mode`、`curve`、`value`）で記述する。補間曲線は `SC_CURVE_STEP`、`SC_CURVE_LINEAR`、`SC_CURVE_QUAD_OUT`、`SC_CURVE_COSINE_IN_OUT`、`SC_CURVE_NATIVE` の 5 種を持つ。離散通知は `struct sc_scene_event` で `(prev_elapsed, elapsed]` 区間内の発火を返す。
- **回転モード（`enum sc_track_mode`）。**
  - `SC_TRACK_POS_ABS`: 絶対角度（rad、アンラップ表現）。`[-π, π]` への自動丸めは行わない。
  - `SC_TRACK_POS_REL`: セグメント開始時のトラック現在角度からの相対変位（rad）。`+4π` のような 360° 超の多回転を連続補間する。
  - `SC_TRACK_VELOCITY`: 角速度（rad/s）。`duration_ms == 0` は Scene 終了またはプリエンプトまで続く無限回転を表す。
- **速度→位置遷移のアンチアンワインディング。** `SC_TRACK_VELOCITY` で蓄積した多回転の後に `SC_TRACK_POS_ABS` へ遷移する際、開始角度を目標角度からの最短角経路（`target + wrap_pi(pos - target)`、`[-π, π]` 幅）へ正規化し、複数回転の逆巻き戻しを防ぐ。`SC_TRACK_POS_REL` への遷移時は開始角度を `[-π, π]` へ正規化したうえで相対変位を加算する。
- **二重出力ビュー（Sample / Segment）とゼロドリフト時刻。** `sc_scene_step()` は 1 回の呼び出しで `struct sc_scene_step_out` に両ビューを返す。
  - **Sample ビュー（`samples[SC_SCENE_MAX_TRACKS]`）**: 現在時刻 `now_ms` における各トラックの即時評価値（描画・毎ティック制御向け。`SC_CURVE_NATIVE` は線形評価）。
  - **Segment ビュー（`cmds[]`）**: セグメント突入時および上位レーン終了による所有権復帰時にのみ 1 回発行するコマンド（サーボドライバ・ネイティブ補間向け）。`remaining_ms = end_ms - elapsed_ms` を絶対経過時刻から算出するため累積ドリフトが生じない。
  - **イベント駆動スケジューリング（`next_delay_ms`）**: 次のセグメント境界・イベント発火・ライトステップ開始／フェード終了・Scene 終了／ループ折り返しまでの最短ミリ秒（予定なし時は `-1`）を返す。
- **LED 発光チャンネル（`struct sc_light_step`・`enum sc_light_pattern`・`enum sc_hue_mode`・`struct sc_light_output`）。** `SC_RES_LIGHT` を要求する Scene は最大 `SC_SCENE_MAX_LIGHT_STEPS`（8）件の単調増加な `light_steps[]` を持てる。
  - **発光パターン（`enum sc_light_pattern`）**: `SC_LIGHT_OFF`（消灯）、`SC_LIGHT_SOLID`（単色点灯）、`SC_LIGHT_BLINK`（`period_ms` 前半点灯・後半消灯）、`SC_LIGHT_BREATH`（`0.5 - 0.5 * cos(2π * phase)` による呼吸変調）、`SC_LIGHT_RAINBOW`（`period_ms` で色相環を連続回転）、`SC_LIGHT_FADE`（直前の評価 HSV から目標 `(hue_deg, sat, val)` へ `duration_ms` と `curve` で連続補間。直前が消灯・非アクティブ時は `(target_hue, target_sat, 0)` を起点とし、誤色相のちらつきを防ぐ）。
  - **色相補間モード（`enum sc_hue_mode`）**: `SC_HUE_SHORTEST`（360° 色相環上の最短弧、例: `350° → 10°` は `0°` 経由）と `SC_HUE_DIRECT`（アンラップ直線補間、例: `0° → 720°` で色相環を 2 周掃引）。
  - **出力とバス抑制（`struct sc_light_output`・`sc_hsv_to_rgb()`）**: 最高優先度レーンの `SC_RES_LIGHT` 所有 Scene が LED チャンネルを勝ち取り、`active`・`changed`・`pattern`・`scene_id`・`period_ms`・`remaining_ms` と毎ステップ最新評価した HSV／RGB（`r`, `g`, `b`）を返す。`changed` は勝者 `scene_id`・ステップ切替・点灯⇔消灯遷移時のみ `1` となるため、I2C パターンドライバ（PY32 等）の冗長送信を抑えつつ、WS2812B 等の毎フレーム色更新も同時に満たす。

## 4. 顔の AVDS 統一計画

1. **既存組み込み顔の段階移行。** まず `simple` と `jitome` の 2 顔を AVDS バイトコードへ移植し、CoreS3 実機（COM12）で現行 `face_design.cpp` と描画 FPS、最長フレーム間隔、内部 RAM 空き、フラッシュ消費量を比較計測する。
2. **顔モーションの共通化。** まばたき・呼吸・サッカードの数式を `core/expression/face_motion.{h,c}` へ抽出し、AVDS レンダラへ渡すパラメータ構造体を両ポートで統一する。
3. **非 AVDS 実装の縮退。** CoreS3 計測で性能・メモリ条件を満たした顔から `face_design.cpp` および Piu 側の個別顔実装を削除する。

## 5. Mini App の共通契約

両ポートで食い違っていた制限値と挙動を、以下の単一契約へ揃える。

| 項目 | 統一仕様 | 根拠と補足 |
| --- | --- | --- |
| **ID 形式** | `^[a-z0-9]+(?:[._-][a-z0-9]+)*$`、長さ 1〜64 バイト、一意 | 両ポートで既に一致している。 |
| **タイトル** | 前後空白トリム後に空でないこと、UTF-8 最大 64 バイト（表示省略は UI 側） | 従来の 32 文字（Moddable）と 128 バイト（ESP-IDF）の中間で固定長バッファに収める。 |
| **登録上限** | 1 MOD あたり最大 8 件 | ESP-IDF の固定配列 `std::array<sc_mini_app, 8>` と一致させ、ヒープ断片化を防ぐ。 |
| **ソート順** | タイトルのバイト辞書順（同値は ID の辞書順） | ロケール依存（`localeCompare`）を廃し、Linux・ESP-IDF・Moddable で同一順序を保証する。 |
| **アイコン集合** | `SC_MINI_ICON_*` の 18 種を正準とし、未対応ポートは `default` へフォールバック | 既存 42 MOD の利用実績を維持する。 |
| **終了時の資源ポリシー** | 画面・入力・キャンバス・タイマーは終了時に必ず解放する。音声再生（`podcast`・`web_radio`・`media_player`）は `background_audio = true` を明示したアプリのみ顔画面復帰後も継続を許可し、別音声の開始または MOD アンロード時に解放する。 | 既存 3 MOD の要件と画面遷移リーク防止を両立する。 |
| **空ランチャー文言** | ハードコード日本語を禁止し、ホスト側 i18n キーを参照する | `stackchan_launcher.inc` と `mini-app-launcher.ts` の双方にある既存バグを解消する。 |

## 6. 実装順序と検証ゲート

1. **ステップ 1（土台整理）。** `installed.cpp` 重複削除、`install_package` の `core/mod/` 昇格、`volume.hpp` 機種定数分離、`approval_text.hpp` の文言注入化、`zone_settings.hpp` の検証と修正。
2. **ステップ 2（汎用純粋ロジックの `core/` 化）。** `core/input/gestures.{h,c}` と `core/motion/gaze.{h,c}` を Variant A 契約で切り出し、ESP-IDF と Moddable の両ポートへ接続する。
3. **ステップ 3（Scene 調停・顔モーション・Mini App 契約）。** 第 3 節の Scene 調停状態機械と第 5 節の Mini App メタデータ検証を `core/` へ追加し、AVDS 組み込み顔 1 種の CoreS3 計測へ進む。

すべてのステップで以下を必須ゲートとする。

- `python3 firmware/ports/esp_idf/tools/check_layout.py` 全通過
- `python3 firmware/ports/esp_idf/tests/verify.py` 全通過
- Moddable の `mcconfig -m -p lin -t build` 通過（追加した `host/core/*.manifest.json` ブリッジを含む）
- 同一入力列に対する Linux 単体テストと両ポートの出力一致
