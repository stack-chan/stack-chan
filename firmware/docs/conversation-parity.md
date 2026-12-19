# C++ MOD の会話パイプライン

基準は Moddable develop `3906ecfa92402bc8074c9f9914d45b6b62556a89`。C++ 側は ShapoGFX UI の `b5aecc1ca` から開始した。両方の履歴をマージせず、対応する動作を移植した。

## MOD での使い分け

- 音声認識、モデル、読み上げを個別に選ぶ場合は [ai_stackchan](../packages/examples/ai_stackchan/mod.cpp) のように `CascadedConversation` と `PipelineSlot<CascadedConversation>` を保持する。PTT を押したら入力を許可し、離したらミュートして認識を完了する。再生待ちには送信時の ID を渡し、成功した後だけ履歴の読み上げ済みフラグを更新する。
- WebRTC は [webrtc_conversation.hpp](../sdk/core/include/stackchan/webrtc_conversation.hpp) の `voice::LiveSession session{options}` を使う。設定はセッションより長く保持する。`start()` は接続要求を受け付けた時点で戻る。タイマーで `status()` を読み、接続後に `mute(bool)` を使う。終了と MOD のアンロードで `close()` を呼ぶ。任意のテキスト送信、初期ミュート、履歴注入、接続後の音量変更には対応しない。ホストが音声を所有し、遠隔終了の確認は別に必要。経路確認 MOD は10秒で終了待ちを打ち切る。
- [WebSocket と XiaoZhi](../packages/examples/chat_audioio/socket_conversation.hpp) は同じスロットで音声の取得、音量、マイク入力、送信可否と解放を管理する。接続先ごとの通信、ツール、Opus の処理はワーカーと MOD に残る。汎用のテキスト送信と遠隔割り込みは提供していない。
- パイプライン単体を使う場合は `start(scope)` 後にタイマーで `check()` を呼び、取消や致命的エラーを処理する。終了中に再入した場合は `SC_BUSY`。開始中の終了要求は開始処理が戻ってから処理する。終了失敗後のスロットは再利用できない。プロバイダーは正常な終了後にリスナーを呼んではならない。

## PC で確認した範囲

`firmware` から以下を実行する。比較には Node 24 と基準コミットを含む Git 履歴が必要。Windows では最後の引数に `.exe` を付ける。

```sh
cmake -S core/conversation/tests -B ports/esp_idf/build/voice/native -G Ninja
cmake --build ports/esp_idf/build/voice/native
ctest --test-dir ports/esp_idf/build/voice/native --output-on-failure
node sdk/tests/pipeline-parity.mjs ./ports/esp_idf/build/voice/native/conversation_pipeline
```

- 初期ミュート解除、開始中の終了、終了失敗、外部取消の4シナリオで、取得・ゲート操作・終了・解放順が Moddable と一致した。Node では Timer を置き換えた。C++ の遅延通知と TTS 割り込みは別のネイティブ試験で確認した。
- 実際の MOD をローカルの模擬ホストで実行した。AI 会話は画面と物理ボタンで各15往復、カメラツール、履歴更新、途中の押し直しを確認。経路確認は Responses と Chat Completions 各6往復、WebRTC の委譲なし・ホスト委譲・クライアント委譲、終了待ちの期限を確認した。WebRTC 通常版とリアクション版、起動語、WebSocket 5種、XiaoZhi も wasm3 で確認した。
- 同じ `mod.py build`、Wasm MVP、C++17、`-Oz` の通常版 WebRTC パッケージは起点 7,554 B、採用版 10,023 B。open、入力ゲート、close を関数ポインターで間接呼び出しする試作は 10,162 B。両方式で同じ wasm3 テストを実行した。比較用コードは製品に含めていない。これはパッケージサイズであり RAM 使用量や遅延は未計測。
- 実機、外部サービス、実 Opus、通信品質、ESP-IDF 全体のビルドは未確認。Dock RTC の押下元と turnId を扱う PTT、複数文の分割再生、JS の非同期終了期限と遅延解放の完全な再現は残っている。

## 会話契約の移植前比較

Moddable [3906ecfa9](https://github.com/stack-chan/stack-chan/tree/3906ecfa92402bc8074c9f9914d45b6b62556a89/firmware/host/modules/voice) と C++ `b5aecc1ca` のコード、テストの期待値を比較した。以下は移植前の状態であり、実機試験の結果ではない。JS のパスは `firmware/host/modules`、C++ は `firmware` を起点とする。

| 操作 | Moddable の契約・試験 | C++ 起点での到達点と差 |
|---|---|---|
| 開始・能力判定 | `voice/index.ts` は Cascade を公開し、`available-conversations.ts` は同じ音声ランタイムと機材が揃う場合に Live を返す | [Pipeline](../sdk/core/include/stackchan/voice.hpp) は単一使用で入力種別とロールを検査。[Live SDK](../sdk/core/include/stackchan/live.hpp) は独立したホスト呼び出し。Live で任意のテキスト送信ができるとは限らない |
| 中断・履歴・再生 | `voice/contracts.ts` はローカル停止、遠隔キャンセル、履歴修復、再開可否を区別 | [Cascade](../sdk/core/include/stackchan/cascaded_conversation.hpp) は世代別に STT、Agent、TTS を進め、再生確認を扱う。[所有権試験](../sdk/tests/cascade_ownership.cpp) は中断、古い通知、再生完了、解放を検査。履歴の保持と更新は呼び出し元にも責務がある |
| 取消・終了 | `voice/pipeline.ts` と `__tests__/pipeline.test.ts` は起動中の取消、終了の再入、終了失敗時のリース隔離、遅延解放を扱う | `voice_contracts.hpp` の Scope は取消フラグ。Pipeline は終了結果を保持し、プロバイダー終了失敗時にリースを返さない。JS の非同期完了通知と期限をフラグだけでは表現できない |
| WebRTC・ミュート | `realtime-conversation` と `voice/live-options.ts` が Live とイベント購読を提供 | [live_host.cpp](../ports/esp_idf/components/live_peer/live_host.cpp) は入力を止め、要求と応答を照合してミュートを反映。[live_duplex.cpp](../ports/esp_idf/components/live_peer/live_duplex.cpp) が音声を取得・解放する。Pipeline からの二重取得を避ける必要がある |
| 起動語・手動開始 | `voice/__tests__/wake-conversation.test.ts` は同時開始を一本化し、検出器の終了確認前や旧セッションからの開始を防ぐ | [WakeListening](../packages/examples/openai_live_webrtc/wake_listening.hpp) が検出器とマイクを解放し、[MOD](../packages/examples/openai_live_webrtc/mod.cpp) が待機再開を判断。検出器の解放失敗と会話終了を別々に扱う |
| STT・LLM・TTS・ツール | `voice/cascaded.ts` の注入可能な各段と `voice/__tests__/conversation.test.ts` | [ai_stackchan](../packages/examples/ai_stackchan/mod.cpp) は PTT とカメラツール、[direct.cpp](../packages/examples/voice_path_check/direct.cpp) は Responses と Chat Completions を利用。JS の複数文を分割して再生完了を一件にまとめる試験に対し、C++ の `writeReply()` は返答全体を一度に渡す |
| WebSocket・XiaoZhi | `conversation/__tests__/server-realtime-model` は接続先ごとのメッセージと音声を検証 | [WebSocket](../packages/examples/voice_path_check/websocket/mod.cpp) と [XiaoZhi](../packages/examples/voice_path_check/xiaozhi/mod.cpp) は MOD 側で音声を取得。OpenAI、Deepgram、Gemini、Hume、ElevenLabs のワーカーと XiaoZhi の Opus 処理は WebRTC のホスト所有経路と分かれている |
| Dock PTT と口パク | [dock_rtc](https://github.com/stack-chan/stack-chan/tree/3906ecfa92402bc8074c9f9914d45b6b62556a89/firmware/mods/examples/dock_rtc) は押下元・turnId を追跡し、開始、解放、時間切れ取消を送信。口は再生レベルで動く | 同名の C++ MOD は未移植。Live のミュートだけでは Dock のターン境界と取消は再現できない |

## 実機での確認順序

1. 起動語検出と手動開始を重ねる。検出器の終了後に音声を一度だけ取得し、終了失敗なら次の取得を止める。
2. 初回ミュート中に終了し、後から応答を届ける。入力再開、重複解放、旧セッションの通知が起きないことを確認する。
3. 録音、推論、再生を順に中断し、次のターン中に古い再生完了を届ける。履歴と字幕、口パクの対象が新しいターンから戻らないことを確認する。
4. 終了要求後に切断と期限切れを起こす。遠隔終了の確認、ローカル資源の解放、再開可否を別々に記録する。
