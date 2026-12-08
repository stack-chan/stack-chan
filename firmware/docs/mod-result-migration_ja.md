# MOD の名前空間と操作結果

MOD の `StackchanContext` は機能別の名前空間を提供します。旧 flat API は型だけでなく実行時にもなくなりました。新ホスト向けにソースを変更し、MOD を再ビルドしてください。

| 旧 API | 新 API |
| --- | --- |
| `say` / `sing` / `record` / `tone` / `playAudio` | `context.audio` |
| `pose` / `lookAt` / `lookAway` / `setPose` / `setTorque` | `context.motion` |
| `setEmotion` / `setColor` / `setEyeOpen` / `setMouthOpen` | `context.face` |
| `button` / `touch` / `touchPanel` / `imu` | `context.input` |
| `led` / `lightOn` / `lightOff` / `lightBlink` / `lightRainbow` | `context.lighting` |
| `drawer` / `showBalloon` / `hideBalloon` | `context.ui` |
| `network` / `localPeer` | `context.connectivity` |
| `remoteSession` | `context.conversation.remoteSession` |

カメラを使うには `context.camera?.open(...)` で撮影セッションを開きます。成功したら `result.value.capture(...)` で撮影できます。カメラ非対応の機種では `context.camera` は `undefined` です。

`audio.say` と `audio.sing` は `Maybe` の代わりに、`stackchan-result` の `Result` を返します。 `audio.record`、`audio.tone`、`audio.playAudio`、`motion.setPose`、`motion.setTorque`、`motion.withTemporaryTorque` も、実行結果を同じ形式で返します。`playAudio` では成功の意味は再生完了で、音声を再生しなかった場合はエラーです。 `audio.setSpeechPlayback`、`conversation.remoteSession` の開始・停止・有効化・無効化、`lifecycle.close` も Result で失敗を返します。 `withTemporaryTorque` の作業関数も `Result` を返します。操作のエラーは `error.code` で判定し、表示やログには `error.message` を使えます。

```ts
const result = await context.audio.say('こんにちは')
if (result.ok === false) {
  context.ui.showBalloon(result.error.message)
}
```

オプションの機器は `undefined`、高頻度のイベントはコールバックのままです。変換は公開の操作境界で行い、PCM や描画処理、サーボドライバー内部では `Result` を作りません。
