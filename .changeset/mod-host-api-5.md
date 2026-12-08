---
"stack-chan": major
---

MOD のフラット API を廃止し、`robot.face` や `robot.audio` などの用途別 API と `Result` に統一します。既存の MOD を移行し、新しい公開 SDK で再ビルドしてください。ホスト API 5 と一致しない MOD はインストール時に拒否され、ホスト更新前に書き込まれた古い MOD は新しいホストで実行されません。
