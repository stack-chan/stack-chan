# Stack-chan のケースを SolidCraft で編集する

Open a machine assembly in SolidCraft 0.61.0 and keep the folder tree intact. Edit the linked parts and update links from the innermost assembly outwards. See [measurements and known collisions](verification.md) before printing.

設計の正本はこのディレクトリの `.sc` です。ZIP では `solidcraft/` 一式を展開してください。機種名のファイルから組立を開き、寸法はリンク先の部品で変更します。Fusion、外部フォント、元の STEP は編集に不要です。

|開くファイル|部品の場所|組立の対象|対応するモーションドライバー|
|---|---|---|---|
|`RS30X.sc`|`case_RS30X/`|v0、RS30X|`rs30x-driver.ts`|
|`SG90.sc`|`case_SG90/`|v0、SG90|`sg90-driver.ts`|
|`SCS0009.sc`|`case_SCS0009/`|v0、SCS0009|`scservo-driver.ts`|
|`XL330.sc`|`v1/`|v1、XL330|`dynamixel-driver.ts`|
|`avatar2/mechanism.sc`|`avatar2/`|Fusion v52 の機構3部品|RS304MD の配置を参照|

公開ガイドでは v0 は基板 v0.2.1 と M5Stack Core 系・Core2、v1 は基板 v1.0 と CoreS3 の構成です。ドライバーは `firmware/ports/moddable/host/modules/motion/` にあります。**CAD の角度を実機の動作限界に使わないでください。** 旧形状にも干渉があります。[検証記録](verification.md)に組合せと角度を記載しました。

## 編集と組立

- `Pan` と `Tilt` を駆動します。機種別の構成表（Configurations）で `400mAh`、`640mAh`、`AAA`、`Casio` を選べます。初期表示は 400 mAh です。`rail_lift` は持ち上げ量、`pull_back` は後方への移動量です。着座時は両方 0 mm です。電池ケースを外した状態は各機種の `case.sc` で開けます。
- シェルの `wall` は内側の肉厚、`pad_hole` は取付穴径です。バックパックも `wall` を持ちます。v1 の歯車は `gear_XL330.sc` の `Standard` と `Narrow` で切り替えます。組立の2か所は Standard を指定しています。`v1/feet.sc` で底板の挿抜を確認できます。
- 保存後に子から順に **Update Links** を実行します。底板なら `feet_bottom.sc` → `feet.sc` → `case.sc` → `XL330.sc` の順です。表示していない構成のリンクも更新します。
- `avatar2/avatar2.sc` は電装品を含む照合用です。`references/` とともに移行時の照合にのみ使用し、リポジトリと ZIP には含めていません。部品、組立、参照品の区別は[検証記録](verification.md)を参照してください。

## Export STEP, STL and ZIP

`build.py` reads the repository's `case/solidcraft/` directory. Edit the designs there, or copy the edited parts and updated parent assemblies from the extracted ZIP's `solidcraft/` folder back to the same relative paths under `case/solidcraft/`. Review the diff before rebuilding.

On Windows x64, install Python 3.14.7 and [SolidCraft CLI 0.61.0](https://github.com/tangency-labs/solidcraft/releases/tag/v0.61.0). Add the folder containing `solidcraft-cli.exe` to `PATH` or set `$env:SOLIDCRAFT_CLI` to its absolute executable path. Run the PowerShell commands below from the repository root.

If the build reports stale links, save your edits and run **Update Links** from the innermost assembly outwards, including inactive configurations. To update all parents from the CLI, append `--refresh` to the last command. This writes the parent files. Review their changes alongside the edited parts, then rerun the tests and build without `--refresh`.

Extract `stack-chan-cases.zip` with its folders intact. Open the editable assemblies in `solidcraft/`. The `assemblies/` folder contains STEP files with backpacks. The model and `backpack/` folders contain STEP and printable STL files.

### STEP・STL・ZIP を作る

`build.py` はリポジトリの `case/solidcraft/` を読みます。この中の設計を直接編集してください。展開した ZIP の `solidcraft/` で編集した場合は、変更した部品と更新した親組立を `case/solidcraft/` 内の同じ相対パスに戻し、差分を確認してから再生成します。

リポジトリのルートで実行します。Windows x64、Python 3.14.7、[SolidCraft CLI 0.61.0](https://github.com/tangency-labs/solidcraft/releases/tag/v0.61.0) を使用します。CLI は PATH に置くか、`SOLIDCRAFT_CLI` に実行ファイルの絶対パスを設定します。

```powershell
python -m venv .venv-cad
$python = '.\.venv-cad\Scripts\python.exe'
& $python -m pip install --only-binary=:all: -r case/solidcraft/requirements.txt
& $python case/solidcraft/test_build.py
& $python case/solidcraft/build.py --out stack-chan-cases.zip
```

リンクが古いとビルドは停止します。変更を取り込むときだけ `--refresh` を付けて再実行し、保存された親の差分を子と一緒に確認してください。CI は更新済みの設計を検査し、成功した ZIP を Actions の成果物に保存します。従来のファイル、リンク、ファームウェアのリリースには触れません。

ZIP の `assemblies/` は電池ケース付きの組立 STEP、各機種と `backpack/` は部品や組立の STEP と印刷用 STL です。SG90・SCS0009 のブラケットは前後を `_f`・`_b` に分けます。`SHA256SUMS.txt` で内容を確認できます。リポジトリのライセンスは Apache-2.0 です。寄稿品・外部参照品は同梱していません。
