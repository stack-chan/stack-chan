# 外部会話サービスの受入手順

移植元は `c8fc50f1`。下表の実測は [移植一覧](example-ports.md) の CoreS3 / COM12 記録を引用したもの。実サービス、聴取、WebRTC の描画計測はいずれも未実施。各行・各方式を個別に採否判定する。

| MOD | LAN で確認済み | 実サービスで試す入口と固有の判定 |
| --- | --- | --- |
| [ai_stackchan](../../../../packages/examples/ai_stackchan/README.md) | PTT 2往復、マイク、カメラ、96,000出力フレーム | 押して発話し離して送信。Whisper → Responses → Speech。色を付けた試験カードを見せて観察を依頼し、カードの色と回答を照合。再押下で中断。 |
| [ai_stackchan_api](../../tests/http_server/README.md) | ローカル SSE、503、次の要求への復帰 | HTTP の POST /chat にフォーム text を渡し、実 Responses の返答本文と端末の日本語音声を照合。入力はテキスト。 |
| [chatgpt](../../tests/chatgpt_hil/README.md) | WS 入力3件、Responses の503後に再受付 | 実際の文字起こし送信元から端末の WS に2発話分を送り、転記、実 Responses の回答、辞書音声を順に照合。送信元の認識料金は別計上。 |
| [minimal_voice](../../../../packages/examples/minimal_voice/README.md) | ローカル Responses / Speech 2往復 | 起動し固定入力 Hello. と What did I just say? の順序、2問目の答え、読み上げ完了を確認。合成中に終了して再起動し、最初の質問から完走。 |
| [chat_audioio](../../../../packages/examples/chat_audioio/README.md) | WS 5形式。Hume 48 kHz を10回再生、各回 underrun 0 | 下記 WS 5方式を通常 MOD で各1セッション。実マイクから話し、返答終了後の次発話受付と停止後の再接続を確認。 |
| [openai_live_webrtc](../../components/live_peer/README.md) | ローカル双方向 Opus、ミュート・解除、終了 | 実 Realtime セッションを手動開始。ミュート中の発話が転記されず、解除後の発話には応答し、終了後に再接続できること。 |
| [voice_path_check](../../../../packages/examples/voice_path_check/README.md) | [HTTPS 2方式・RTC 3方式](../../../../packages/examples/voice_path_check/tests/README.md)、[WS 5方式](../../../../packages/examples/voice_path_check/websocket/README.md)、[XiaoZhi](../../tests/xiaozhi/README.md) | 下記の各経路で Drawer の Start test → 2往復 → Stop test。停止後、新しいセッションで1往復。 |

## 方式ごとの実行単位

- 直接 HTTPS は cascade の Responses SSE と Chat Completions SSE を別々にビルドする。リンク先の設定に従い、後者は llm.kind=chat と対応する HTTPS endpoint を指定。Record / Send で6秒以内の発話を送り、STT の転記、モデル回答、Speech 出力の順に記録する。
- WS は OpenAI Realtime、Gemini Live、Deepgram Agent、Hume EVI、ElevenLabs Agent を MOD ごと・サービスごとに分ける。voice_path_check はリンク先の chat.type を使い、ready: speak で発話する。Hume と ElevenLabs は既存 configID / agentID を指定する。XiaoZhi v1 は別の対向と認証を用意し、接続、発話のパケット化、返答、終了を同じ試験票に記録する。
- WebRTC は voice_path_check の none / hosted / client を別パッケージで実行する。LAN のマイク音検出は順に30 / 24 / 17パケット。実サービスでは none に追加推論がないこと、hosted は指定モデルを受理し委譲した回答が届くこと、client は同じジョブに対する独立 HTTPS Responses 要求と対応する返信が各1件であることを匿名化したイベントで確かめる。

## 実行と採点

1. 実行前に担当者が対象機とポート、利用を許可するサービス・モデル・予算上限を指定する。経路ごとに、委譲先を含む全サービスの料金条件と利用可能枠を確認する。予定呼数・最大入出力量から計算した合計見積上限が承認枠内に収まると確認できるまで、その経路は起動しない。通常パッケージと公開サービスの接続先を照合し、ホスト SHA、MOD SHA-256、設定名、出力音量、試験時刻を記録する。キー入りパッケージは共有しない。
2. 同一セッションで「合言葉は青い月です。復唱してください」「さっきの合言葉は何ですか」と入力する。固定入力の minimal_voice は表の英文を使う。2問とも返答が完了し、2問目が直前の答えを参照できれば合格。各ターンの転記または投入文、返信文、入力終了から音声開始までの秒数を記録する。
3. 次の返答中に表の中断操作を行う。専用操作のない MOD はアンロードして再起動する。停止後に古い返答が再開せず、新しい入力1件に1回答が最後まで届くこと。停止から無音まで、および再受付までの秒数を残す。
4. 聴取者は端末スピーカーで共通課題の合言葉と返答末尾を聞き取り、返信文と照合する。minimal_voice は固定英文2問で採点する。2問目への返答から、最初の発話を指す語と返答末尾を聞き取って記録し、実際の2問目の返信文と照合する。聞き取れない語、欠落、反復、意図しない音切れを時刻付きで数える。合格は語の一致と音切れ0件。ログのみの場合は聴取未確認とする。
5. RTC 3方式は同じホスト・音量で各3回、「1から30まで順に読み上げて」と依頼する。最初から最後の出力フレームまで時刻同期した描画トレースとスピーカー録音を取る。各回の返信秒数、描画フレーム時刻列、FPS（区間内の描画間隔数÷その合計秒）、最大間隔 ms、underrun 増分、聴取した音切れの回数と最長 ms を残す。採点用の暫定目標は全回20 FPS以上、最大100 ms以下、underrun・可聴欠落各0。描画時刻が2点未満、録音欠損、自然な間と欠落を判別できない場合は判定保留。方式別に3回の生値を提示する。実サービスでこの計測と聴取を終えるまで各方式は未確認とする。暫定閾値の設定や過去の LAN パケット検出だけでは実測合格にしない。

試験票は「MOD / 方式 / 実行 SHA / 証跡リンク / 2往復 / 中断復帰 / 聴取 / RTC 計測 / 合否・未確認理由」を1試行1行で残す。ログは認証情報と個人の発話を除く。失敗時はその経路を止め、修正は別 PR で扱う。

## サービスと費用判断

OpenAI は文字起こし・テキスト推論・画像入力・音声合成・Realtime 音声のうち各行で使う分だけ見積もる。RTC の hosted / client は委譲モデルの利用枠も確認する。他の WS 4社はそれぞれ対象モデル、音声分数、アカウントの利用枠を確認し、XiaoZhi と文字起こし送信元は対向運営者の費用条件を確認する。契約・残枠・応答長が未確定のため金額は未算出。担当者が回数と最大接続分数から上限を決めた経路のみ実行する。
