# Scene

首・表情・エフェクト・手・小物を一つのタイムラインで制御する MOD です。ドロワーの **Play scene** で始め、**Pause scene**、**Seek scene**、**Stop scene** で操作できます。

```ts
const { scene: Scene } = robot
const created = Scene.create({
  durationMs: 1600,
  cues: [
    { atMs: 0, frame: { expression: Emotion.DOUBTFUL, effect: 'thinking' } },
    { atMs: 500, frame: { neck: { yaw: 0.15, pitch: -0.35 }, expression: Emotion.HAPPY, effect: 'idea' } },
  ],
})
if (!created.ok) return created.error
const scene = created.value
await scene.play()
await scene.seekTo(500)
await scene.pause()
await scene.stop()
```

`Scene` は MOD のコンテキストに属します。異なる Scene が同時に表示や首を取り合うと、後から操作した側に `busy` が返ります。`Scene.create()` は `Result`、4つの操作は `Promise<Result>` を返します。再生中に出力が失敗すると `status` が `failed` になり、`lastError` で理由を取得できます。

- `Frame` を直接渡すと、一枚の表示を作れます。時間を指定する場合は `Timeline` に昇順の `atMs` を指定します。省略した項目は、それまでの値を保ちます。表示トラックの `null` は、その表示を外します。
- `seekTo(ms)` は指定時点の状態を適用します。途中のキューを順番に実行しません。エフェクトもシーン時刻に合わせて描画されます。
- `pause()` は位置と表示を維持します。最後のキューに到達しても表示は維持します。不要になったら `stop()` を呼んでください。
- 最初の首の指定まではモーターのトルクを保持しません。その時刻より前へシークするとトルク保持だけを解放し、サーボに新しい位置指令は送りません。
- `stop()` は Scene の表示とトルク保持だけを解放し、時刻を0に戻します。首を元の位置へ動かし直さず、他の機能の表情やトルク要求を上書きしません。送信中のモーション指令を取り消す契約ではありません。
- 首の角度はラジアンで、実際の動作範囲は機種別ドライバーで制限されます。手と小物は画面の座標です。小物には色と寸法を指定し、必要なら同梱のテクスチャを使えます。

書き込みせずにアーカイブを作る場合は、`firmware` から以下を実行します。

```sh
npm run mod:build -- mods/examples/scene/manifest.json
```
