# ShapoUI PoC

C++17 と ShapoGFX 1.36.2 で、親からの相対配置、クリップ、重なり順、ヒットテスト、差分描画、Slider を扱う。ShapoGFX 本体と利用側をともに `SHAPOGFX_FORMAT_RGB565=1` でビルドする。

## 使い方

[単体例](test.cpp) は Stack-chan のヘッダーを使わず、重なる部品と Slider を描く。

1. 画面ごとに `Projection<N>` を保持する。N は最大ノード数で、上限は256。ノードの内容は呼び出し側が所有する。
2. 変更時に `layout` へ親が先に並ぶノード列を渡す。親は0が画面、1以上が親の添字に1を足した値。内容や親子関係が変わったノードは changed を立てる。初回に背景全体を塗る場合は dirty に画面矩形を設定する。
3. `hit` は画面座標で最前面から判定する。対象がなければ count を返す。無効なボタンの背後を押せないようにする場合は、対象を選んでから有効状態を判定する。
4. `render` に RGB565 作業領域と画素数を渡す。最低でも変更領域の1行分が必要。各帯の背景を塗り、`paint` で交差する全ノードを描き、次の帯までに転送またはコピーを終える。
5. 独自描画には `Band::surface()` を使う。描画先はクリップ済みで、ノードの左上は `bounds.x - canvas.originX` と `bounds.y - canvas.originY`。状態更新は分割描画の外で行う。

[ESP-IDF 側](../../ports/esp_idf/main/stackchan_widgets.cpp) は既存の WidgetComponents を読み、セッション、16ノードの ABI、テーマ、キーボード、ジェスチャー、LCD への転送を担当する。実機の Avatar3D は回転時に Viewport3D を黒背景で描画し、以前の輪郭を消す。[CoreS3 の比較結果](../../ports/esp_idf/docs/host/avatar-viewport-bench.md) を参照。現在の [Viewport3D の部分更新](../../ports/moddable/benchmarks/shapoui/viewport3d.md) では、C++ と XS が投影範囲と描画結果を再利用する。

## 離れた変更領域

左右の目のように離れた部品は、単一の外接矩形で再描画すると間の背景まで転送する。
[DirtyRegion](dirty_region.hpp) は固定長の配列で旧位置と新位置を個別に保持する。
重なった矩形は統合し、容量を超えたら全画面を対象にする。描画中のヒープ確保はない。

```cpp
shapoui::DirtyRegion<4> changes{viewport};
if (firstFrame) changes.full();
if (!tree.layout(viewport, count, readNode, [&](auto from, auto to) {
        changes.moved(from, to);
    })) return false;
if (!changes.render(pixels, capacityPixels, [&](shapoui::Band band) {
        band.fill(viewport, background);
        tree.paint(band, drawNode);
        send(band);
    })) return false;
changes.clear();
tree.dirty = {};
```

`changes.render` は全矩形の1行分が入ることを事前に検査し、各帯を同期的に渡す。
転送に失敗したら次回は `full()` で同期し直す。移動・削除の際には背景と重なった部品も描き直す。
既存の `Projection::dirty` と `Projection::render` は従来どおり単一矩形として使える。

## Linux / WSL での確認

リポジトリのルートから実行する。GCC、GNU ld、Bash が必要。既存の ShapoGFX を使う場合は `STACKCHAN_SHAPOGFX_SOURCE` に固定リビジョンのディレクトリを指定できる。

```sh
cd firmware/ports/esp_idf
# .shapo-gfx が未取得の場合のみ
git clone --depth 1 --branch v1.36.2 https://github.com/shapoco/shapo-gfx.git .shapo-gfx
bash tests/shapoui.sh
```

単体例と実際の DrawerModel を通る操作テストを実行する。移行前後の比較では、同じ操作列の各時点で転送内容を320×240画素の画面に反映し、全画面を連結して比較する。

```sh
out=$(mktemp -d)
git show 3172240ea:firmware/ports/esp_idf/main/stackchan_widgets.cpp > "$out/before.cpp"
WIDGET_SOURCE="$out/before.cpp" bash tests/shapoui.sh dump > "$out/before.raw"
bash tests/shapoui.sh dump > "$out/after.raw"
cmp "$out/before.raw" "$out/after.raw"
```

## Canvas と 3D の合成

[合成例](composite.cpp) は背景 Canvas を親とし、3D 表示領域と Slider をこの順に重ねる。Slider の値でモデルの Y 軸回転を変更する。LCD の代わりにテスト用の配列へ各帯をコピーする。3D 専用の画面バッファは使わない。

- `Projection::compose` は変更領域にかかる各ノードを最初の描画直前に一度だけ prepare し、各帯を paint して転送後に逆順で finish する。全帯の描画が終わるまで、ツリーとシーンの状態を変えない。背景ノードが変更領域全体を塗る。
- [Viewport3D](viewport3d.hpp) はノード全体のサイズで初期化済みの Graphics3D を借りる。クリップに合わせて読み出し座標をずらし、背景をクリアせずに同じ RGB565 領域へ描く。各表示領域には独立したレンダラーが必要。マテリアルと作業領域は finish まで保持する。
- 2D 専用の利用者は従来通り shapoui.hpp だけでよい。3D を使う場合は ShapoGFX の gfx3d もリンクする。

`bash tests/shapoui.sh` は合成例も実行し、分割描画と一括描画、部分更新、無変更時の準備回数、前景の入力判定、回転後の再描画を検証する。プレビューを生成するには firmware/ports/esp_idf で次を実行する。24 fps は再生用の指定で、実機の測定値ではない。

```sh
bash tests/shapoui.sh --frames > /tmp/shapoui-frames.raw
ffmpeg -f rawvideo -pixel_format rgb565le -video_size 320x240 -framerate 24 \
  -i /tmp/shapoui-frames.raw -filter_complex 'split[a][b];[a]palettegen[p];[b][p]paletteuse=dither=none' \
  -loop 0 /tmp/shapoui-composite.gif
```

[画面合成とCoreS3実測](../../ports/esp_idf/docs/host/screen-tree-bench.md) に、Avatar と Drawer のクリップおよび部分転送の分担を記載した。

## ComponentTree と Widget ABI v1

[ComponentTree](component_tree.hpp) は描画先と独立した固定容量のノードプール。容量は1〜256で選ぶ。画面を開く側が非ゼロのセッション番号を発行し、ノードは親から順に追加する。IDは1始まりで0はルートを示す。参照には必ずセッションとIDの両方を使い、同一セッション内でIDを再利用しない。画面の破棄で一括解放する。

[C ヘッダー](../../abi/include/shapoui.h) で定義した sui_request を1件ずつ渡す。操作は SUI_CREATE と SUI_SET。前者は成功時に node.id を返す。後者は property に応じて text、color（Sliderでは0〜100の値）、bounds.y のいずれかを読む。画面の所有者が同期とスナップショット取得を担う。複数操作の原子的な commit や個別削除は未実装。

レイアウトは親に指定する。固定寸法の子を Row は横、Column は縦に gap を挟んで並べる。Stack と Absolute はいずれも親の padding を加えた原点に対する相対配置。重なり順とクリップは既存 Projection が処理する。Cursor は配置のたびにゼロ初期化し、全ノードを挿入順に1回ずつ処理する。

Stack-chan の SDK は MainScreenHandle の従来の操作に加えて layout(parent, bounds, direction, gap, padding, background) を提供する。ホストは SC_UI_REQUEST で受信し、component と描画用の kind の組み合わせを検証する。kind が0のときは基本部品の既定値を使う。装飾ボタン、キーボード、画像などの描画規則はホストが保持する。ホストの SUI_TEXT はラベルと電波強度行、SUI_COLOR は対応するボタン、SUI_TOP はスクロール領域の子に限定している。

旧Widgetバイナリは再ビルドが必要。ホストの変更マスクとMOD通知形式は従来の16ノード向け。押下・値変更の判定には sui_event を使い、既存の整数通知へ変換している。文字列はインライン64 Bで、長文にはホスト固有の既存機構を使う。[XS バインディング](../../ports/moddable/benchmarks/shapoui/README.md) は Moddable 版で選択可能。OpenUI 変換と可変長プールは未実装。

[CoreS3での比較と再現方法](../../ports/esp_idf/docs/host/widget-abi-bench.md)

## ホストの Component

アプリ側の ComponentTree<N> は sui_node を所有する。ホスト側は Component に描画種別と行番号だけを加えた Part を使い、ComponentTree<N, Part> を構築する。両者が親からの相対座標と Row / Column のレイアウトを共有する。親を先に追加し、各ノードの親には append が返す1始まりのIDを渡す。0はルートを表す。ホストの木は毎フレーム再構築するので、そのIDはフレームを跨いで保持しない。

[MainView](../../ports/esp_idf/main/main_view.hpp) は描画前に構成を確定する。Avatar は描画タスクが準備した表情と3D描画結果を参照する。AppBar は Row のセルを、DrawerMenu は表示中の行と固定見出しを登録する。各部品の描画先は Projection が親領域と転送帯との交差で決める。音声・ポーズ・表情を束ねる Scene と ShapoGFX の3Dシーンは独立している。

[CoreS3での移植前後の比較](../../ports/esp_idf/docs/host/main-view-bench.md)
