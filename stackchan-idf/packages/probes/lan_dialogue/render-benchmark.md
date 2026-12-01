# CoreS3 描画ホストの会話中の比較

比較には、返答の全 PCM がゲストから投入され、試験音源の長さに相当するフレームがミキサーに出力されたターンを使う。16 kHz の16.1秒の音源なら、投入は257,600フレーム、48 kHzでの出力は772,800フレームになる。転送バイト数が合っていても出力が欠けた場合、測定はエラーで終了する。返答中の描画 FPS と最長フレーム間隔に加え、最初の非ゼロ音声出力から最初の LCD 転送完了までの待ち時間を `first_frame_after_output_ms` に記録する。

Windows の一時ホットスポットを使う場合は、ESP-IDF 5.5.2 で `idf.py -C packages/probes/lan_dialogue/tests/provision -B build/dialogue-provision -DIDF_TARGET=esp32s3 build` を実行する。生成したアプリは試験用 Wi-Fi を USB から1回受け取り、製品と同じ保存処理を実行する。両ホストに同じ LAN 用 CA、描画計測、タッチコンソールを組み込み、ゲートウェイのアクセス先をホットスポットの IPv4 アドレスに合わせる。

```powershell
python packages/probes/lan_dialogue/tests/hotspot_benchmark.py --port COM12 --address 192.168.137.1 --before $before --after $after --table $table --package $dialogue --drawer-package $drawer --provision build/dialogue-provision/dialogue_test_network.bin --tls $tls --ca $ca --fixture $markedFixture --output $newResultDirectory
```

ランナーは Windows のホットスポットがオフであることを確かめ、試験中だけ有効な2.4 GHz WPA2接続を作る。音量設定がない個体ではホストの世代によって既定値が変わるため、比較中は `tts.volume` に `0.1` を保存して読み返す。同じ接続と10%の音量で各ホストで3回会話し、同じ Drawer MOD を30回開閉して内部 RAM を測る。終了時にはホットスポットを停止して Windows の保存設定を照合し、COM12 の起動前に退避した6領域と元の起動世代を復元する。

同じ CoreS3、MOD、PC スピーカーの位置と音量、Wi-Fi を使う。両ホストで `CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y` にする。Windows の日本語 Haruka と NumPy を使用する。最初に、全試行で使う質問と返答の WAV を一度だけ作成する。

```powershell
python packages/probes/lan_dialogue/render_fixture.py prepare build/render-fixture
```

各ホストの測定では新しい証跡ディレクトリを使う。既存の LAN 会話 MOD を、このゲートウェイの HTTPS origin に対して一度だけビルドする。TLS 証明書・秘密鍵のパスは通常の LAN 会話ゲートウェイと同じ。既存の ReazonSpeech 環境の NumPy を使う場合は、ゲートウェイの Python で `$env:PYTHONPATH = "$env:LOCALAPPDATA/stackchan-dialogue/sherpa"` を設定する。

```powershell
python packages/probes/lan_dialogue/windows_provider.py --bind 0.0.0.0 --port 8448 --tls "$env:LOCALAPPDATA/stackchan-dialogue/tls" --reazonspeech "$env:LOCALAPPDATA/stackchan-dialogue/models/reazonspeech-k2" --render-fixture build/render-fixture --evidence-dir build/baseline-events
```

別のシェルでホストと MOD のファイルを指定して測定する。スクリプトは両ファイルを本体から読み戻して照合し、マイクの起動ログを待って PC から質問音声を再生する。ゲートウェイはマイク録音と固定刺激の相関を確認して同じ質問文を返し、会話履歴を照合して固定の返答文を返す。HTTPS のチャンクサイズとペーシングには通常のゲートウェイの処理を使う。

```powershell
python packages/probes/lan_dialogue/render_fixture.py run build/render-fixture --port COM12 --label baseline --host-image build/baseline/stack-chan-host.bin --mod build/packages/benchmark-dialogue.scmod --evidence build/baseline-events --output build/baseline.json
```

候補ホストを通常更新し、同じゲートウェイを別の証跡ディレクトリで起動して同じ回数測る。最後に 2 つの JSON を比較する。

```powershell
python packages/probes/lan_dialogue/render_fixture.py compare build/baseline.json build/lvgl.json
```

各ターンの返答中 FPS は、返答音声の開始から終了までに完了した LCD フレームの最初と最後のタイムスタンプから算出する。記録には最長フレーム間隔、発話終了から再生開始までの時間、音声アンダーラン回数、最大オーディオ間隔、入力・出力サンプル数を含む。返答遅延は固定応答ゲートウェイでの値。人が感じる音切れを確認するときは、同一条件での外部録音または聴取結果を併記する。

測定スクリプトは再生ごとに固有の ID を発行する。再生窓の外の録音や一致しない環境音は `fixture_ignored` に記録し、返答の成績に含めない。波形アンカーの判定を満たさない場合、指定した ReazonSpeech で録音の全文を照合する。固定音声の事前認識で「公演」と書き取った場合だけ、その表記も同じ質問として扱う。

一致する入力を得られないときは、本体を再起動して同じ WAV を再生する。既定の上限は各測定につき4回で、`--attempts` で変更できる。質問が認識された後の返答失敗はその測定のエラーにする。結果には採用した再生番号と波形・全文のどちらで一致したかを記録する。

区別できない環境音が続く場合は、別ディレクトリの質問 WAV に2周波数の符号を重ねる。 `python packages/probes/lan_dialogue/acoustic_watermark.py build/render-fixture build/marked-fixture` を一度だけ実行し、比較する両ホストで同じ出力ディレクトリを指定する。生成時に元質問と返答が符号として検出されないこと、返答PCMが元と一致することを確認する。測定では8記号中7記号以上を時間順に2回検出し、逆順符号と異なる符号の対照を通過した入力だけを採用する。未加工の質問を使った既存測定は元の比較組に残す。
