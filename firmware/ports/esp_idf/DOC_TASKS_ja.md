# C++ 版ドキュメントの整備タスク

比較元は develop の `6c5b14e90`。JS 版の [文書一覧](../moddable/docs/README_ja.md) に対応する 33 ファイルとポートの入口を初回の対象とする。チェックは文書の整備を表し、機能の移植や実機検証を意味しない。

既存の [ホストの説明](README.md) と [SDK の導入・サンプル一覧](../../sdk/README.md) は再利用する。Web ツールは C++ 版での利用可否を明記し、Piu 固有の方針は C++ 描画の検証方法に置き換える。

## README

- [x] [JS](../moddable/README.md) → [README.md](README.md)
- [x] [JS](../moddable/README_ja.md) → [README_ja.md](README_ja.md)

## docs/README

- [x] [JS](../moddable/docs/README.md) → [docs/README.md](docs/README.md)
- [x] [JS](../moddable/docs/README_ja.md) → [docs/README_ja.md](docs/README_ja.md)

## docs/setup/

- [x] [JS](../moddable/docs/setup/flashing-firmware-web.md) → [docs/setup/flashing-firmware-web.md](docs/setup/flashing-firmware-web.md)
- [x] [JS](../moddable/docs/setup/flashing-firmware-web_ja.md) → [docs/setup/flashing-firmware-web_ja.md](docs/setup/flashing-firmware-web_ja.md)
- [x] [JS](../moddable/docs/setup/flashing-firmware.md) → [docs/setup/flashing-firmware.md](docs/setup/flashing-firmware.md)
- [x] [JS](../moddable/docs/setup/flashing-firmware_ja.md) → [docs/setup/flashing-firmware_ja.md](docs/setup/flashing-firmware_ja.md)
- [x] [JS](../moddable/docs/setup/getting-started.md) → [docs/setup/getting-started.md](docs/setup/getting-started.md)
- [x] [JS](../moddable/docs/setup/getting-started_ja.md) → [docs/setup/getting-started_ja.md](docs/setup/getting-started_ja.md)
- [x] [JS](../moddable/docs/setup/setting-preferences-web.md) → [docs/setup/setting-preferences-web.md](docs/setup/setting-preferences-web.md)
- [x] [JS](../moddable/docs/setup/setting-preferences-web_ja.md) → [docs/setup/setting-preferences-web_ja.md](docs/setup/setting-preferences-web_ja.md)

## docs/mod/

- [x] [JS](../moddable/docs/mod/api.md) → [docs/mod/api.md](docs/mod/api.md)
- [x] [JS](../moddable/docs/mod/api_ja.md) → [docs/mod/api_ja.md](docs/mod/api_ja.md)
- [x] [JS](../moddable/docs/mod/implementation-guide.md) → [docs/mod/implementation-guide.md](docs/mod/implementation-guide.md)
- [x] [JS](../moddable/docs/mod/implementation-guide_ja.md) → [docs/mod/implementation-guide_ja.md](docs/mod/implementation-guide_ja.md)
- [x] [JS](../moddable/docs/mod/local-peer-communication.md) → [docs/mod/local-peer-communication.md](docs/mod/local-peer-communication.md)
- [x] [JS](../moddable/docs/mod/local-peer-communication_ja.md) → [docs/mod/local-peer-communication_ja.md](docs/mod/local-peer-communication_ja.md)
- [x] [JS](../moddable/docs/mod/localization.md) → [docs/mod/localization.md](docs/mod/localization.md)
- [x] [JS](../moddable/docs/mod/localization_ja.md) → [docs/mod/localization_ja.md](docs/mod/localization_ja.md)
- [x] [JS](../moddable/docs/mod/mini-apps_ja.md) → [docs/mod/mini-apps_ja.md](docs/mod/mini-apps_ja.md)

## docs/voice/

- [x] [JS](../moddable/docs/voice/ai-tools.md) → [docs/voice/ai-tools.md](docs/voice/ai-tools.md)
- [x] [JS](../moddable/docs/voice/sanotts_ja.md) → [docs/voice/sanotts_ja.md](docs/voice/sanotts_ja.md)
- [x] [JS](../moddable/docs/voice/stackchan-voice-adapters.md) → [docs/voice/stackchan-voice-adapters.md](docs/voice/stackchan-voice-adapters.md)
- [x] [JS](../moddable/docs/voice/stackchan-voice.md) → [docs/voice/stackchan-voice.md](docs/voice/stackchan-voice.md)
- [x] [JS](../moddable/docs/voice/text-to-speech.md) → [docs/voice/text-to-speech.md](docs/voice/text-to-speech.md)
- [x] [JS](../moddable/docs/voice/text-to-speech_ja.md) → [docs/voice/text-to-speech_ja.md](docs/voice/text-to-speech_ja.md)
- [x] [JS](../moddable/docs/voice/voice-quickstart.md) → [docs/voice/voice-quickstart.md](docs/voice/voice-quickstart.md)

## docs/host/

- [x] [JS](../moddable/docs/host/android-usb-audio.md) → [docs/host/android-usb-audio.md](docs/host/android-usb-audio.md)
- [x] [JS](../moddable/docs/host/hardware-test.md) → [docs/host/hardware-test.md](docs/host/hardware-test.md)
- [x] [JS](../moddable/docs/host/hardware-test_ja.md) → [docs/host/hardware-test_ja.md](docs/host/hardware-test_ja.md)
- [x] [JS](../moddable/docs/host/image-face.md) → [docs/host/image-face.md](docs/host/image-face.md)
- [x] [JS](../moddable/docs/host/m5stackchan-cores3-smoke.md) → [docs/host/m5stackchan-cores3-smoke.md](docs/host/m5stackchan-cores3-smoke.md)
- [x] [JS](../moddable/docs/host/piu-performance-policy.md) → [docs/host/rendering-performance.md](docs/host/rendering-performance.md)
- [x] [JS](../moddable/docs/host/sd-files.md) → [docs/host/sd-files.md](docs/host/sd-files.md)

## その他

以下はポートの文書一覧に含まれない 44 件。JS 固有のツール、資産や未移植の機能も含むため、各項目について新規作成・既存資料への集約・対象外のいずれかを判断する。

- [ ] [benchmarks/jitome-face/README.md](../moddable/benchmarks/jitome-face/README.md) — C++ 側の対応試験と再現手順の有無を確認する
- [ ] [host/modules/ai/README.md](../moddable/host/modules/ai/README.md) — ai に対応するホスト機能と個別解説の要否を確認する
- [ ] [host/modules/audio/__tests__/http-throughput-device/README_ja.md](../moddable/host/modules/audio/__tests__/http-throughput-device/README_ja.md) — C++ 側の対応試験と再現手順の有無を確認する
- [ ] [host/modules/audio/__tests__/web-radio-device/README_ja.md](../moddable/host/modules/audio/__tests__/web-radio-device/README_ja.md) — C++ 側の対応試験と再現手順の有無を確認する
- [ ] [host/modules/connectivity/README.md](../moddable/host/modules/connectivity/README.md) — connectivity に対応するホスト機能と個別解説の要否を確認する
- [ ] [host/modules/connectivity/mcp-client/__tests__/mcp-client-service/README.md](../moddable/host/modules/connectivity/mcp-client/__tests__/mcp-client-service/README.md) — C++ 側の対応試験と再現手順の有無を確認する
- [ ] [host/modules/connectivity/mcp-server/README.md](../moddable/host/modules/connectivity/mcp-server/README.md) — connectivity に対応するホスト機能と個別解説の要否を確認する
- [ ] [host/modules/connectivity/mcp-server/__tests__/mcp-server-service/README.md](../moddable/host/modules/connectivity/mcp-server/__tests__/mcp-server-service/README.md) — C++ 側の対応試験と再現手順の有無を確認する
- [ ] [host/modules/conversation/__tests__/README.md](../moddable/host/modules/conversation/__tests__/README.md) — C++ 側の対応試験と再現手順の有無を確認する
- [ ] [host/modules/muse-gadget/LICENSES.md](../moddable/host/modules/muse-gadget/LICENSES.md) — C++ 側で使う素材・依存の出典と既存の表記を照合する
- [ ] [host/modules/realtime-conversation/LICENSES.md](../moddable/host/modules/realtime-conversation/LICENSES.md) — C++ 側で使う素材・依存の出典と既存の表記を照合する
- [ ] [host/modules/realtime-conversation/README.md](../moddable/host/modules/realtime-conversation/README.md) — realtime-conversation に対応するホスト機能と個別解説の要否を確認する
- [ ] [host/modules/ui/assets/fonts/StackchanCJK-Regular.README.md](../moddable/host/modules/ui/assets/fonts/StackchanCJK-Regular.README.md) — C++ 側で使う素材・依存の出典と既存の表記を照合する
- [ ] [host/modules/ui/components/foundation/__tests__/ui-controls/README.md](../moddable/host/modules/ui/components/foundation/__tests__/ui-controls/README.md) — C++ 側の対応試験と再現手順の有無を確認する
- [ ] [host/modules/ui/components/hands/assets/README.md](../moddable/host/modules/ui/components/hands/assets/README.md) — C++ 側で使う素材・依存の出典と既存の表記を照合する
- [ ] [host/modules/ui/components/hands/assets/generation-prompt.md](../moddable/host/modules/ui/components/hands/assets/generation-prompt.md) — C++ 側で使う素材・依存の出典と既存の表記を照合する
- [ ] [host/modules/wakeword-wakenet/README.md](../moddable/host/modules/wakeword-wakenet/README.md) — wakeword-wakenet に対応するホスト機能と個別解説の要否を確認する
- [ ] [mods/README.md](../moddable/mods/README.md) — SDK のサンプル一覧から各例への導線を整える
- [ ] [mods/README_ja.md](../moddable/mods/README_ja.md) — SDK のサンプル一覧から各例への導線を整える
- [ ] [mods/examples/ai_conversation/README.md](../moddable/mods/examples/ai_conversation/README.md) — C++ の ai_conversation で再現できる操作と制約を整理する
- [ ] [mods/examples/avatar-dsl/README.md](../moddable/mods/examples/avatar-dsl/README.md) — C++ の avatar-dsl で再現できる操作と制約を整理する
- [ ] [mods/examples/avatar-dsl/VALIDATION.md](../moddable/mods/examples/avatar-dsl/VALIDATION.md) — C++ の avatar-dsl で再現できる操作と制約を整理する
- [ ] [mods/examples/dock_rtc/README.md](../moddable/mods/examples/dock_rtc/README.md) — SDK の未収録理由を案内する（対応例なし）
- [ ] [mods/examples/media_player/README.md](../moddable/mods/examples/media_player/README.md) — C++ の media_player で再現できる操作と制約を整理する
- [ ] [mods/examples/media_player/podcast/README.md](../moddable/mods/examples/media_player/podcast/README.md) — C++ の media_player で再現できる操作と制約を整理する
- [ ] [mods/examples/media_player/podcast/__tests__/podcast-artwork/tjpgd/README.md](../moddable/mods/examples/media_player/podcast/__tests__/podcast-artwork/tjpgd/README.md) — C++ の media_player で再現できる操作と制約を整理する
- [ ] [mods/examples/media_player/podcast/assets/README.md](../moddable/mods/examples/media_player/podcast/assets/README.md) — C++ の media_player で再現できる操作と制約を整理する
- [ ] [mods/examples/media_player/web_radio/README_ja.md](../moddable/mods/examples/media_player/web_radio/README_ja.md) — C++ の media_player で再現できる操作と制約を整理する
- [ ] [mods/examples/mediapipe_ble/README_ja.md](../moddable/mods/examples/mediapipe_ble/README_ja.md) — C++ の mediapipe_ble で再現できる操作と制約を整理する
- [ ] [mods/examples/muse_conversation/README.md](../moddable/mods/examples/muse_conversation/README.md) — SDK の未収録理由を案内する（対応例なし）
- [ ] [mods/examples/pose_sync/README_ja.md](../moddable/mods/examples/pose_sync/README_ja.md) — C++ の pose_sync で再現できる操作と制約を整理する
- [ ] [mods/examples/rfid/README.md](../moddable/mods/examples/rfid/README.md) — C++ の rfid で再現できる操作と制約を整理する
- [ ] [mods/examples/stackchan_minigames/README.md](../moddable/mods/examples/stackchan_minigames/README.md) — C++ の stackchan_minigames で再現できる操作と制約を整理する
- [ ] [mods/examples/stackchan_minigames/README_ja.md](../moddable/mods/examples/stackchan_minigames/README_ja.md) — C++ の stackchan_minigames で再現できる操作と制約を整理する
- [ ] [mods/examples/stackchan_minigames/mini_app_sample/README_ja.md](../moddable/mods/examples/stackchan_minigames/mini_app_sample/README_ja.md) — C++ の stackchan_minigames で再現できる操作と制約を整理する
- [ ] [mods/examples/stackchan_minigames/mini_app_ui_sample/README_ja.md](../moddable/mods/examples/stackchan_minigames/mini_app_ui_sample/README_ja.md) — C++ の stackchan_minigames で再現できる操作と制約を整理する
- [ ] [mods/examples/stackchan_minigames/stackchan_catch/README.md](../moddable/mods/examples/stackchan_minigames/stackchan_catch/README.md) — C++ の stackchan_minigames で再現できる操作と制約を整理する
- [ ] [mods/examples/stackchan_minigames/stackchan_catch/README_ja.md](../moddable/mods/examples/stackchan_minigames/stackchan_catch/README_ja.md) — C++ の stackchan_minigames で再現できる操作と制約を整理する
- [ ] [mods/examples/unit_temperature/README_ja.md](../moddable/mods/examples/unit_temperature/README_ja.md) — C++ の unit_temperature で再現できる操作と制約を整理する
- [ ] [scripts/README.md](../moddable/scripts/README.md) — JS 専用の手順を除き、SDK とホストの開発手順で代替できるか確認する
- [ ] [scripts/README_ja.md](../moddable/scripts/README_ja.md) — JS 専用の手順を除き、SDK とホストの開発手順で代替できるか確認する
- [ ] [tools/mod-cli/GUIDE.ja.md](../moddable/tools/mod-cli/GUIDE.ja.md) — JS 専用の手順を除き、SDK とホストの開発手順で代替できるか確認する
- [ ] [tools/typedoc/README.md](../moddable/tools/typedoc/README.md) — JS 専用の手順を除き、SDK とホストの開発手順で代替できるか確認する
- [ ] [typings/mod/README.md](../moddable/typings/mod/README.md) — JS 専用の手順を除き、SDK とホストの開発手順で代替できるか確認する
