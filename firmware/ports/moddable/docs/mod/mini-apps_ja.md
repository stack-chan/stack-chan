# ミニアプリ

**ミニアプリ**は、通常の顔画面を一時的に置き換え、AppBar の下に Piu の UI を表示する小さなアプリケーションです。
この機能は experimental であり、API と外部 archive の形式は変更される可能性があります。

## 画面の所有範囲

`robot.ui.setMain` で表示する MOD のルートもホストの安全領域に配置されます。画面固有の余白を重ねて指定しないでください。
ミニアプリではさらに AppBar の高さをホストが差し引きます。

ホストは画面の安全領域から AppBar の高さを引き、残りの幅と高さを `MiniAppContext` の `width` と `height` で渡します。
320 × 240 の画面では 320 × 196、M5StopWatch では 320 × 276 です。ルートは `left: 0, top: 0` に配置します。
タッチイベントの座標は Piu の画面座標です。部品内の位置が必要な場合は `x - content.x`、`y - content.y` で求めます。
ミニアプリのルートは `clip: true` の viewport に入るため、通常の描画は AppBar へはみ出しません。

```text
Application
├── 安全領域
│   └── ミニアプリ viewport（AppBar の下、clip: true）
│       └── ミニアプリが返した Piu Container
├── AppBar（ホスト所有）
├── Overlay（ホスト所有）
└── Drawer（ホスト所有）
```

ランチャーと実行画面では、AppBar の左上に「戻る」ボタンが常に表示されます。
ランチャーで押すと顔画面へ戻り、実行画面で押すとミニアプリを破棄して顔画面へ戻ります。

顔画面では、顔をタップすると AppBar の操作ボタンが 4 秒間表示されます。
ドロワーボタンと、ミニアプリ登録時のアプリ一覧ボタンは同時に表示・非表示となり、どちらを開くかを AppBar 上で選択します。
顔タップだけではドロワーを開きません。

## 組み込みアプリの登録

Host API 9 の MOD は、`defineMod` の `setup(context)` から `context.ui.miniApps.register` を呼び出します。
戻り値は登録解除関数であり、実行中のアプリを登録解除した場合もホストが顔画面へ戻してから破棄します。`defineMod` 経由で登録したミニアプリは、MOD の終了時にホストが自動で登録解除します。

```ts
import { defineMod } from 'mod-kit'
import { Container, Label, Skin, Style } from 'piu/MC'
import type { MiniAppContext, MiniAppDefinition } from 'mini-app'

const ink = new Style({ font: 'k8x12-12', color: '#111111', horizontal: 'center', vertical: 'middle' })
const bg = new Skin({ fill: '#ffffff' })

function createHelloApp({ width, height, context }: MiniAppContext): Container {
	const label = new Label(null, { left: 0, right: 0, top: 0, bottom: 0, style: ink, string: 'Hello' })

	context?.input.button?.a?.subscribe((event) => {
		if (event.pressed) label.string = 'Pressed!'
	})

	return new Container(null, { left: 0, top: 0, width, height, skin: bg, contents: [label] })
}

const helloApp: MiniAppDefinition = {
	id: 'example.hello',
	title: 'Hello',
	create: createHelloApp,
}

export default defineMod({
	setup(context) {
		context.ui.miniApps.register(helloApp)
	},
})
```

`create` は Piu の `Container` を返します。ミニアプリ内では外側の `setup(context)` を参照せず、`create({ context })` に渡されるミニアプリ専用の `context` を使ってください（詳細は [MOD 実装ガイド](./implementation-guide_ja.md) のレシピ 7 を参照）。
`context` 経由で確保したボタン購読や音声などの資源はミニアプリ終了時に自動で解放されます。タイマーやソケットなど `context` の外で確保した資源は、`create({ scope })` の `scope.own` に同期的な解放処理を登録してください。
ホストはミニアプリの終了時や、`create` が例外を投げたり同期的に `close()` を呼んだりしたときに、登録と逆の順序で解放処理を実行します。スコープが閉じた後に登録した処理は、その場で実行されます。
コンテナの Behavior に `onDispose` があれば、通常終了時はホストが解放処理を実行する前に呼び出します。ただし、`create` が同期的に `close()` を呼んだ場合は子ライフサイクルが先に閉じるため、`onDispose` 実行時点で `scope.own` に登録した資源がすでに解放されている点に注意してください。

## 外部 archive の形式

外部ミニアプリは、archive の `miniapp` module から定義の配列を default export します。
[ミニアプリショーケース](../../mods/examples/stackchan_minigames/README_ja.md)は、4本のミニアプリを1つの `miniapp` モジュールにまとめ、MOD Gallery で1パッケージとして配布します。

- [JUMP](../../mods/examples/stackchan_minigames/mini_app_sample/) は、1つの `Port` でｽﾀｯｸﾁｬﾝのジャンプゲームを描画します。
- [CATCH](../../mods/examples/stackchan_minigames/stackchan_catch/) は、固定ポーズを切り替えながら、最大2個のアイテムが続けて落ちてくるゲームを描画します。
- [UI Playground](../../mods/examples/stackchan_minigames/mini_app_ui_sample/) では、選択肢、ヘルプ、通知を試せます。
- [Touch Check](../../mods/examples/stackchan_minigames/touch_check/miniapp.ts) は、タップやドラッグの画面座標と軌跡を表示します。

```ts
import type { MiniAppDefinition } from 'capabilities'
import { Container } from 'piu/MC'

const app: MiniAppDefinition = {
  id: 'example.external',
  title: 'External',
  create: () => new Container(),
}

export default [app]
```

外部 archive では `miniapp`、`piu/MC`、`piu/Timeline` だけを import できます。
`piu/MC` からは `Application` を除いた描画用 API だけが公開されます。

同じ archive に従来の `mod` moduleを含めることもできます。
ホストは`mod`をホストrealmへ、`miniapp`をCompartmentへそれぞれ独立して読み込みます。
`mod.onLaunch()`が`false`を返した場合はpackage全体の起動を中止し、contextを作らず、mini-appも登録しません。

この複合形式は、mini-appへ機能を追加するための権限境界ではありません。
`mod`はネットワーク、センサ、サーボを含むホストAPIへアクセスできるため、archive全体が信頼済みコードとして扱われます。
将来runtime contextごとのpermissionを導入する場合は、要求する権限を宣言し、ユーザーの許可後に必要な参照だけをCompartmentへ渡す設計が必要です。

## containment の保証範囲

Moddable の linker が作る read-only snapshot は、SES の post-lockdown に相当する状態です。
ホストは `Compartment` を作り、外部ミニアプリの global と import を制限します。
外部コードへ渡す追加の global は、その archive 内のリソースを読むための `archive` だけです。
`Modules`、ネットワーク、デバイス I/O、ホストの `Application` は渡しません。

しかし、この構成は「未信頼コードに対する完全な sandbox」を保証しません。
その理由は、Compartment 内で作った生の Piu オブジェクトをホストの表示ツリーへ接続するためです。
Piu の constructor と prototype もホストと共有するため、親子参照、イベント配送、prototype の変更を通じてホスト側へ影響しないことは、現在の API では証明できません。

したがって、現段階の外部ミニアプリは信頼できるコードだけをインストールしてください。
未信頼コードを扱うには、描画コマンドを検証する membrane を挟むか、別の XS machine で実行して表示リストだけを受け取る設計が必要です。

なお、`mod`を含む複合archiveでは、`mod`がホストrealmで実行されるため、このcontainmentはpackage全体には適用されません。

## 多層 UI の性能確認

ホストが追加する Piu 階層は、AppBar を避ける一つの viewport だけです。
ミニアプリごとに `Application` を入れ子にはしません。

Core2 で階層の影響を比較するため、深さ 0、4、8、16 の同じアニメーションを順番に動かす benchmark を用意しています。

```console
npm run benchmark:mini-app-layers:build
npm run benchmark:mini-app-layers:flash
```

benchmark は 5 秒ごとに Frames Drawn、Pixels Drawn、Piu Command List Used、XS の slot と chunk の使用量を出力します。
暫定的な確認基準は、深さ 16 の frames per second が深さ 0 から 10% を超えて低下しないこと、command list が枯渇しないこと、AppBar の「戻る」操作に目視できる遅延がないことです。
閾値は Core2 実機の測定値を蓄積してから固定します。
