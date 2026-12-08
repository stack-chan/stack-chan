# メディアプレイヤー MOD（M5StackChan CoreS3）

1つのMODからPodcastとWebRadioの2つのmini-appを使えます。両方とも手動で再生を開始し、画面を閉じても再生を続けます。他方を再生すると、それまでの音声ストリームを停止・破棄します。PodcastのRSS・アート取得と選択情報は維持します。

PodcastのRSS、アート、一時停止・再開、シークは既存実装を使用します。対応形式・取得上限はリポジトリの `firmware/mods/examples/media_player/podcast/README.md` を参照してください。WebRadioは直接MP3ストリームを対象とし、HLS、AAC、Radiko、プレイリスト、曲名表示には対応しません。局を選んだだけでは再生せず、接続中・再接続待ちでも■で停止できます。

## 設定とビルド

リポジトリ内の `firmware/mods/examples/media_player/podcast/config.ts` で番組を、`firmware/mods/examples/media_player/web_radio/config.ts` で局を設定します。Webアプリのビルド時に、Galleryの `mod/` に公開するソースをこのディレクトリから生成します。ビルドにはリポジトリのホスト用フォント・型定義とModdable SDK 10.1.1が必要です。

`firmware/` でビルドします。次のコマンドは実機へ書き込みません。

```sh
npm run build:m5stackchan_cores3
npm run mod:build -- mods/examples/media_player/manifest.json --mode=release
```

Galleryの配布用アーカイブを更新する場合は、ビルド後の `dist/bin/esp32/release/media_player/media_player.xsa` を `../web/mod-gallery/samples/media-player/media-player.xsa` にコピーします。

この版のMODはホストAPI 9用です。ファームウェア版の末尾が`+stackchan.9`のホストを使い、MODも同じAPI向けにビルドしてください。

CoreS3では、Podcastの再生開始・再開時のGCに備え、ホストのCスタックを15KiB確保します。10KiBの旧ホストで起きるスタック不足による再起動は、MODだけの更新では直りません。ホストも再ビルドして書き込んでください。[原因と実機での確認手順](../../../../docs/operations/cores3-podcast-native-stack.md)を記録しています。

中国語用ビットマップフォントはNoto Sans CJK SC 2.004由来で、SIL Open Font License 1.1です。Galleryでは `LICENSE.font.txt` を同梱します。ソースと変換方法はリポジトリの `firmware/host/modules/ui/assets/fonts/StackchanCJK-Regular.README.md` に記載しています。

## 再生セッションAPIへの移行

この版のMODには、`context.audio.media.open()` と `stackchan/voice/scope` を提供するホストが必要です。ホストとMODを併せて更新してください。

`open()` は再生ごとのセッションを返します。有限長音声には `mode: 'finite'` を指定します。

```js
import { createVoiceScope } from 'stackchan/voice/scope'

const scope = createVoiceScope()
const opened = await context.audio.media.open(
  { mode: 'finite', url: 'https://example.com/episode.mp3', duration: 180 },
  { signal: scope.signal, volume: 0.1 },
)
if (!opened.ok) throw new Error(opened.error.message)
const episode = opened.value
await episode.pause()
await episode.seek(30)
await episode.resume()
await episode.close()
trace(`${await episode.done}\n`)
```

`duration` とシーク位置は秒単位です。`pause()` は通信・デコーダ・スピーカーを解放し、位置を保持します。`resume()` はその位置から取り直します。一時停止中の `seek()` は移動後も一時停止を保ちます。

有限音源の `seekAccuracy` は既定で `'exact'` です。取得済みのフレーム索引を使い、未取得区間は順に走査します。`{ mode: 'finite', url, seekAccuracy: 'approximate' }` を指定すると、固定ビットレートの候補となる音源で、未取得位置へのRange取得を試します。近い正確な索引がある場合はそちらを優先します。Podcast画面はこの高速経路を選び、推定位置の表示に「約」を付けます。

`progress.positionEstimated` は現在位置が推定であることを表し、既存の `progress.estimated` は再生時間の推定を表します。両者は独立しています。推定位置からの再生終了だけでは、時刻や長さを正確と判定しません。VBRの検出やRange非対応などで高速経路を使えない場合は、フレームを走査する待ち時間が残ります。SDカードや事前ダウンロードは必要ありません。

`done` は末尾の音声を出力して解放を終えると `'ended'`、停止・別セッションへの切り替え・Scopeの取消では `'stopped'` で完了します。再生や解放に失敗した場合はrejectします。`await session.close()` の正常完了時には、そのセッションの通信・Worker・スピーカーを解放済みです。古いセッションの `close()` は、そのセッションだけを対象にします。

ラジオには `mode: 'live'` を指定します。`reconnect` の既定値は `true` です。

```js
const radioScope = createVoiceScope()
const live = await context.audio.media.open(
  { mode: 'live', url: 'https://example.com/radio', reconnect: true },
  { signal: radioScope.signal },
)
if (!live.ok) throw new Error(live.error.message)
const radio = live.value
radio.setVolume(0.1)
radioScope.abort()
await radio.close()
```

`open()`の成功結果には、ライブ音源なら`MediaSession`、有限長音源なら`FiniteMediaSession`が入ります。失敗時は`error.code`で原因を判定できます。両方で `state`、`progress`、`done`、`setVolume()`、`close()` を使えます。`pause()`、`resume()`、`seek()` は `FiniteMediaSession` が提供します。通知は `open()` のoptionsに `onStateChanged` と `onProgress` を渡します。

ホスト外でプレイヤーを直接構築するコードは、コンストラクタにスピーカー取得関数を渡してください。

```js
import MediaPlayer from 'media-player'

const media = new MediaPlayer(() => context.audio.speaker)
```

`WebRadioPlayer` を直接構築する場合も同じ関数を渡します。このスピーカーの音声ランタイムが、発話・会話とメディアの所有権を管理します。`context.audio.media` を使うMODではホストが構築します。`context.audio.webRadio.open()`でもライブ再生セッションを取得できます。

## 共通音量

Drawerの「音量」は既存の `tts.volume` 設定を共有し、大100%・中50%・小25%・ミュート0%を選べます。0～100%は線形の音量値です。メディア出力は既存上限0.2を掛けるため、実際のゲインは0.2・0.1・0.05・0です。同じ割合でもTTSと配信音源の聴感上の音量は異なります。

再生中のメディアには直ちに反映し、接続・再生位置を維持します。ミュートでも受信と再生を続け、音量を戻すと現在位置から聞こえます。Podcastの一時停止後やRadioの再接続後も選択値を維持します。TTSは次の発話から共通値を使い、発話中のゲイン変更は行いません。APIで明示した音量はその呼び出しの指定を優先します。

設定画面で保存した35%などの値は、起動やDrawer表示で変更しません。Drawerの見出しに正確な割合、選択欄に近いプリセットを表示し、選択操作をしたときだけ保存します。

発話・tone・音声バッファ再生はメディアを停止します。発話後の自動再開と再起動後の位置復元はありません。

## 見回す

Drawerの「見回す」は起動時OFFです。ONを選ぶと既存のmotion APIでトルクを有効にし、直ちに視線目標を設定して以後5秒ごとに更新します。OFFでは更新を止め、視線追従を解除してトルクをOFFにします。トルクの有効化が失敗した場合はOFFに戻します。音声の開始・停止や共通音量は変更しません。

実際の移動にはサーボを使用できるホスト設定が必要です。`driver: none` やサーボ電源OFFの試験用インターロックは、このMODから解除しません。

## 実機確認

現在の実機に別のMOD・認証情報がある場合は、置換前に現在のホスト、MOD archive、使用SDK、設定の保存・復元方法を確認してください。MOD archiveを書き込むだけでも既存MODは置き換わります。保存・復元の合意ができるまでは実機へ書き込まないでください。

1. 対応ホストとこのMODを用意し、Wi-Fi設定を保持して起動する。自動再生がないこと、2つのmini-appとDrawer音量を確認する。
2. Podcastで番組・エピソードを選び、再生、一時停止、再開、前後シーク、画像を確認する。画面を閉じて再表示し、継続を確認する。
3. Radioを開いて局を選び、▶で開始する。Podcastが停止し、Radioが続くことを確認する。Podcastの番組変更・RSS更新だけではRadioを止めないことも確認する。
4. Podcastを開始してRadioが停止することを確認する。両方向の切替・局変更・停止を連打しても旧音声や旧表示が戻らないことを確認する。
5. 大・中・小・ミュート・中を選び、メディアの接続と位置が維持されることを確認する。ローカルTTSで同じ設定が次の発話に反映され、メディアが停止し自動再開しないことを確認する。有料TTSは使わない。
6. 接続失敗、切断、再接続待ちでの■、停止後の遅延通知を確認する。Radioは再接続し、Podcastはエラーとなる。停止後に通信や再生が復活しないことを確認する。
7. 設定画面の任意値（例35%）を保存して再起動し、Drawerを開いても値が変わらないことを確認する。試験後は合意した手順で元のホスト・MOD・設定を復元する。

ローカルHTTP試験には `node mods/examples/media_player/podcast/fixture-server.mjs /absolute/path/episode.mp3` を使用できます。公開ストリームの接続性、実MP3デコード、DMA出力、聴感上の品質はCPUの代替依存テストでは確認できません。
