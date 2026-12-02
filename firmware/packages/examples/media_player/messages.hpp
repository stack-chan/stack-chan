#pragma once
#include "stackchan/mod.hpp"

namespace media_suite {
using namespace stackchan;
template <size_t N> bool copyLabel(char (&out)[N], Text value) {
    if (value.size >= N)
        return false;
    detail::copy(out, value.data, value.size);
    out[value.size] = 0;
    return true;
}
bool same(Text a, Text b) {
    return a.size == b.size && !__builtin_memcmp(a.data, b.data, a.size);
}

constexpr stackchan::Translation messages[] = {
    {"podcast.title", {"Podcast", "Podcast", "Podcast"}},
    {"podcast.feeds", {"番組", "Shows", "节目"}},
    {"podcast.episodes", {"エピソード", "Episodes", "单集"}},
    {"podcast.loading", {"取得中…", "Loading…", "正在获取…"}},
    {"podcast.empty", {"エピソードがありません", "No episodes", "没有单集"}},
    {"podcast.back", {"戻る", "Back", "返回"}},
    {"podcast.previous", {"前へ", "Prev", "上一页"}},
    {"podcast.next", {"次へ", "Next", "下一页"}},
    {"podcast.feedField", {"番組: {title}  >", "Show: {title}  >", "节目：{title}  >"}},
    {"podcast.episodeField", {"エピソード: {title}", "Episode: {title}", "单集：{title}"}},
    {"podcast.unregistered", {"未登録", "None", "未注册"}},
    {"podcast.refresh", {"更新", "Retry", "重试"}},
    {"podcast.approximate", {"約{duration}", "~{duration}", "约{duration}"}},
    {"podcast.connecting", {"接続中…", "Connecting…", "正在连接…"}},
    {"podcast.buffering", {"読込中…", "Loading…", "正在加载…"}},
    {"podcast.stalled", {"待機中…", "Waiting…", "正在等待…"}},
    {"podcast.retrying", {"再接続中…", "Reconnecting…", "正在重新连接…"}},
    {"podcast.paused", {"一時停止", "Paused", "已暂停"}},
    {"podcast.ended", {"再生終了", "Ended", "播放结束"}},
    {"podcast.playing", {"再生中", "Playing", "正在播放"}},
    {"podcast.idle", {"停止中", "Stopped", "已停止"}},
    {"podcast.playFailed", {"再生できませんでした", "Playback failed", "播放失败"}},
    {"podcast.hostRequired", {"対応ホストへの更新が必要です", "Update host firmware", "请更新主机固件"}},
    {"podcast.noFeeds", {"番組が登録されていません", "No shows registered", "未注册节目"}},
    {"podcast.networkRequired", {"Wi-Fiに接続してください", "Connect to Wi-Fi", "请连接Wi-Fi"}},
    {"podcast.feedFailed", {"取得できませんでした", "Could not load episodes", "单集获取失败"}},
    {"podcast.seekFailed", {"移動できませんでした", "Seek failed", "跳转失败"}},
    {"podcast.resumeFailed", {"再開できませんでした", "Resume failed", "恢复播放失败"}},
    {"podcast.chooseEpisode", {"エピソードを選択してください", "Select an episode", "请选择单集"}},
    {"podcast.pressPlay", {"再生を押してください", "Press play", "请按播放"}},
    {"radio.title", {"WebRadio", "WebRadio", "网络电台"}},
    {"radio.stations", {"放送局", "Stations", "电台"}},
    {"radio.stationField", {"放送局: {title}  >", "Station: {title}  >", "电台: {title}  >"}},
    {"media.volume", {"音量: {percent}%", "Volume: {percent}%", "音量: {percent}%"}},
    {"media.large", {"大 (100%)", "High (100%)", "大 (100%)"}},
    {"media.medium", {"中 (50%)", "Medium (50%)", "中 (50%)"}},
    {"media.small", {"小 (25%)", "Low (25%)", "小 (25%)"}},
    {"media.mute", {"ミュート", "Mute", "静音"}},
};
}
