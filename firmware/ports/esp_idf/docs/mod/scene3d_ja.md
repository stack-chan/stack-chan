# C++ MOD の 3D 描画

2D の MainCanvas と同じく、描画内容を組み立てて MainScreenHandle::present() に渡します。Host が ShapoGFX を使って描画するため、MOD に描画エンジンをリンクする必要はありません。

## 最小例

通常の ctx.ui.setMain() または ctx.ui.miniApps.openWidgets() で画面を取得します。描画領域は MainCanvas と共通で、AppBar を除いた 320 × 196 px です。

    #include <stackchan/mod.hpp>
    using namespace stackchan;
    static MainScene3D<12> frame;
    Status draw(MainScreenHandle screen) {
        frame.scene.clear(0x18c4);
        frame.scene.camera({2, 1.5f, 5}, {0, 0, 0});
        auto result = frame.scene.triangle({-1,-1,0}, {1,-1,0}, {0,1,0}, 0xf800);
        if (result.isErr()) return result;
        return screen.present(frame);
    }

frame.scene.quad(a,b,c,d,color) は四角形を2三角形に分けます。frame.scene.mesh(vertices,indices,color) は頂点配列と三角形のインデックス配列からまとめて追加します。
単位は任意のモデル座標、Yが上、色は2Dと同じRGB565です。カメラの初期値は (0,0,6) から原点を見た垂直画角55度です。各フレームの頂点やカメラを動かしてアニメーションできます。既存のタイマーと画面コールバックを使用します。

## 画面の所有とエラー

- clear() は背景色と三角形数を更新します。カメラは保持されます。
- present() は1フレーム全体を確定し、ネイティブ描画結果を画面へ反映します。次のフレームに同じバッファを再利用できます。SC_OK は画面の更新受付を示し、LCD転送完了ではありません。
- 3Dの次に2Dの present() を呼べば2D画面に戻ります。両方を同一フレームへ重ねるAPIではありません。
- カメラの有効範囲は各座標 ±64、垂直画角25〜100度、クリップ距離0.25〜256です。視点と注視点の XZ 平面上の距離は 0.1 以上が必要です。真上・真下に近い向きも範囲外になります。
- 三角形は通常MODで最大128、子Wasmでは最大64。色付き・両面・不透明の三角形と奥行き処理に限定しています。テクスチャ、任意のシェーダー、ネイティブポインタ、永続GPUハンドルはありません。
- SC_INVALID は範囲外、非有限値、古い画面、サイズ不正。SC_LIMIT は確保・描画予算超過。SC_BUSY は画面が保持中、別の描画処理中、または前フレームから40ms未満なので次のタイマーで再試行。SC_UNAVAILABLE は描画機能のないHostです。拒否されたフレームで画面は更新しません。
- Back や画面の置き換えで古い画面の所有権を解放します。描画中のスナップショットは最後のLCDストリップまで保持されます。

## 動的な子Wasm

親では次のように 3D 描画だけを許可します。child は終了まで保持してください。

```cpp
#include <stackchan/child.hpp>
stackchan::ChildCanvas child;

template<size_t N>
stackchan::Status startChannel(stackchan::MainScreenHandle screen,
                               stackchan::ChildArtifact<N>& artifact,
                               uint32_t length, const uint8_t (&digest)[32]) {
    return child.open(screen, artifact, length, digest, stackchan::ChildDraw::scene3d);
}
```

従来の既定値 ChildDraw::canvas は2Dだけです。両方必要なら ChildDraw::both を明示します。
開発用のコンパイラが未使用の固定テーブルを生成する場合は、Host側で許可範囲を広げず [child_wasm.py](../../tools/child_wasm.py) で作品バイナリを正規化します。作品のハッシュは正規化後に計算してください。

子は割り当てられた仮想画面 MainScreenHandle{1} に対して同じ present() を使います。1イベント1フレーム、親は frame()、close() で実行・終了を管理します。描画以外の権限は追加されません。

[実例: 無意味テレビ](../../../../packages/examples/meaningless_tv/README.md) は3作品を独立したWasmにしてダウンロード・切替します。現在の検証はPC上の実Wasm3とShapoGFXです。ESP32のFPS、PSRAMの最大同時使用量、音声動作と実LCDは別途実測が必要です。3D画面は必要時のみ約0.5MiBの描画バッファをPSRAMに確保します。既存の3D顔が使用するバッファを即時解放する前提にはせず、顔→3Dアプリ→顔のピークと復帰を測ります。
