# ESP-IDF 版の lint と format

`stackchan-idf` から実行する。C/C++ の書式には clang-format、静的解析には clang-tidy、Python の lint と書式には Ruff を使う。GitHub Actions は ESP-IDF 5.5.2 の公式コンテナで同じ設定とコマンドを実行する。

## 初回準備

ESP-IDF 5.5.2 の開発シェルを使う。Windows では WSL の Linux ファイルシステムで実行すると、ホスト用テストも CI と同じ標準ライブラリで検査できる。

```sh
python "$IDF_PATH/tools/idf_tools.py" install esp-clang
. "$IDF_PATH/export.sh"
python -m pip install -r tools/requirements-quality.txt
python prepare.py
IDF_TOOLCHAIN=clang idf.py -B build/quality -DIDF_TOOLCHAIN=clang reconfigure
IDF_TOOLCHAIN=clang idf.py -C tests/fixtures/wifi_softap -B "$PWD/build/quality/softap" -DIDF_TARGET=esp32s3 -DIDF_TOOLCHAIN=clang reconfigure
cmake -S tests/installed_mod -B build/quality/native -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DSTACKCHAN_LVGL_SOURCE="$PWD/managed_components/lvgl__lvgl"
cmake -S packages/examples/podcast/tests -B build/quality/podcast -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
python tools/quality.py --check-config
python tools/tests/test_quality.py
python tools/check_layout.py
```

`build/quality` は静的解析専用のビルドディレクトリ。CoreS3 ホストは ESP-IDF が生成した Clang のコンパイルコマンドを使って解析する。ほかのビルドディレクトリを使う場合は `--build-dir` で指定する。ゲスト MOD は wasm32 の freestanding 設定、CMake の native テストは `build/quality/native/compile_commands.json` の実ターゲット設定、独立したテストはローカルの C/C++ コンパイラ環境を使う。

## 日常のチェック

```sh
python tools/quality.py
python tools/quality.py --fix-format
python tools/quality.py --base "$(git merge-base HEAD origin/develop)"
```

既定では HEAD に対するステージ済み・未ステージの変更と未追跡ファイルを調べる。新規ファイルは全体、既存ファイルは Git 差分の変更行を検査する。削除だけの差分でも残った行の境界を検査する。構文や型のエラーで解析できない場合は失敗になる。`--fix-format` は対象範囲にフォーマッタを適用する。適用後は通常のチェックを再実行する。

CI の pull request は分岐点、push は直前のコミットを基準にする。ゲート導入前から続くブランチでは、導入コミットの親までを既存コードとして扱う。全履歴の書式を一括変更せずに、変更箇所からチェックを適用できる。全件を監査するには `python tools/quality.py --all` を使う。静的解析だけを調べるときは `--only tidy`、Python だけなら `--only python`、書式だけなら `--only format` を追加する。

対象は Git 管理下の C/C++ ソース・ヘッダーと Python。ダウンロードした依存関係、ビルド生成物、取り込んだままの yxml、データテーブル形式の `.inc` は対象外。AVDS などリポジトリ側で改変した C/C++ 実装は対象に含む。

CoreS3 の解析では、例外を無効にしたコンパイル時に M5GFX の `RESULT_DISABLE_EXCEPTIONS` を選ぶ。依存する scs_servo が未設定の UART を列挙型の値 −1 で表すため、Clang の `enum-constexpr-conversion` は解析を中断するエラーから警告に切り替える。プロジェクトの対象行で発生した警告は clang-tidy がエラーとして扱う。
