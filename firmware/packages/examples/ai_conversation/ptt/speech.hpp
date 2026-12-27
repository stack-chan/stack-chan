#pragma once
#include "stackchan/openai_speech_tts.hpp"
#include "stackchan/responses_model.hpp"
#include "stackchan/stackchan_voice_tts.hpp"
#include "stackchan/whisper_stt.hpp"

namespace ai_stackchan {
using namespace stackchan;
using namespace stackchan::voice;
using Whisper = WhisperSTT<192000 + 2560>;
union MediaWorkspace {
    Whisper whisper;
    struct AgentWorkspace {
        ResponsesModel::Workspace model;
        uint8_t image[32768];
    } agent;
    OpenAISpeechTTS speech;
    StackchanVoiceTTS local;
    MediaWorkspace() {}
};
class SpeechProviders final : public STT, public TTS {
    MediaWorkspace& workspace_;
    Text key_, sttUrl_, ttsUrl_;
    bool local_;

  public:
    SpeechProviders(MediaWorkspace& workspace, Text key, bool local, Text sttUrl, Text ttsUrl)
        : workspace_(workspace), key_(key), sttUrl_(sttUrl), ttsUrl_(ttsUrl), local_(local) {}
    ProviderResult<Transcription*> open(const STT::Options& opts) override {
        auto* stt = new (ResponsesPlacement{&workspace_.whisper}) Whisper(key_, "whisper-1", "ja", sttUrl_);
        return stt->open(opts);
    }
    ProviderResult<Synthesis*> open(const TTS::Options& opts) override {
        if (local_) {
            auto* tts = new (ResponsesPlacement{&workspace_.local}) StackchanVoiceTTS;
            return tts->open(opts);
        }
        auto* tts = new (ResponsesPlacement{&workspace_.speech}) OpenAISpeechTTS(key_, "tts-1", ttsUrl_);
        return tts->open(opts);
    }
    TTS::Capabilities capabilities() const override {
        return {TTS::Capabilities::Input::segmented, TTS::Capabilities::Output::streaming};
    }
    void beginModel() { new (ResponsesPlacement{&workspace_.agent}) MediaWorkspace::AgentWorkspace; }
};
} // namespace ai_stackchan
