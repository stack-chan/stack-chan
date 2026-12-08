# Pose Sync

2台のStack-chanで、首の向きをローカル通信で同期するMODです。Host API 9と、ESP-NOWおよびモーションに対応する機種が必要です。

両方の端末に同じMODを入れ、Drawerの「Pose Sync」を開きます。向きを送る端末で「Leader」、受け取る端末で「Follower」を選びます。「Stop」を選ぶと、その端末の送受信を終了します。

Leaderは首のヨー角とピッチ角を配信します。Followerは受け取った角度を首に反映します。Leaderが定期的に送る挨拶は、Followerの吹き出しに表示されます。

M5StackChan CoreS3にインストールする場合は、`firmware/`で実行します。

```sh
npm run mod:m5stackchan_cores3 -- mods/examples/pose_sync/manifest.json
```
