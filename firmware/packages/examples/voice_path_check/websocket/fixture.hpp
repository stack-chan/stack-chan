#pragma once

int verifyVoicePath(const char* package, std::string_view service) {
    Host h;
    const bool manage = service.ends_with(":managed");
    if (manage)
        service.remove_suffix(8);
    h.deepgram = service == "deepgramAgent";
    h.gemini = service == "googleGeminiLive";
    h.hume = service == "humeAIEVI";
    h.eleven = service == "elevenLabsAgent";
    h.provideId = !manage;
    h.manage = manage;
    std::ifstream file(package, std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    mod_loader::Module guest;
    assert(bytes.size() > 20 && guest.open(bytes.data() + 20, bytes.size() - 20, Host::call, &h));
    auto event = [&](unsigned number) {
        if (!guest.event(number)) {
            std::fprintf(stderr, "%s event %u at %llu ms, reads %u writes %u: %s\n", package, number,
                         (unsigned long long)h.ms, h.reads, h.output, guest.error());
            std::abort();
        }
    };
    auto tick = [&](unsigned count = 1) {
        while (count--) {
            ++h.ms;
            event(SC_TIMER);
        }
    };
    auto start = [&] { event(SC_DRAWER_ACTION_BASE + 1); };
    auto stop = [&] { event(SC_DRAWER_ACTION_BASE + 2); };
    auto closed = [&] { assert(!h.audio && !h.mic && !h.inbox && !h.restOpen); };
    auto ready = [&] {
        start();
        tick(3);
        assert(h.inbox && h.audio && !h.mic);
        if (h.hume)
            h.frame(R"({"type":"chat_metadata"})");
        else if (h.eleven)
            h.frame(R"({"type":"conversation_initiation_metadata"})");
        else if (h.gemini)
            h.frame(R"({"setupComplete":{}})");
        else {
            h.frame(h.deepgram ? R"({"type":"Welcome"})" : R"({"type":"session.created"})");
            h.frame(h.deepgram ? R"({"type":"SettingsApplied"})" : R"({"type":"session.updated"})");
        }
        tick(8);
        assert(h.mic && h.reads && h.balloon == "Audio test: ready: speak");
        if (h.deepgram)
            assert(h.binary.size() == 320 && uint8_t(h.binary[0]) == 0xaa);
        else
            assert(h.sent.back().find(h.hume     ? "audio_input"
                                      : h.eleven ? "user_audio_chunk"
                                      : h.gemini ? "mediaChunks"
                                                 : "input_audio_buffer.append") != std::string::npos);
        for (const auto& packet : h.sent)
            assert(packet.find("set_emotion") == std::string::npos &&
                   packet.find("playTone") == std::string::npos);
    };
    auto replyAudio = [&](unsigned blocks = 1) {
        std::string pcm;
        for (unsigned i = 0; i < blocks; ++i)
            pcm += "AQACAAMA";
        if (h.hume)
            h.frame(std::string(R"({"type":"audio_output","data":")") + std::string(60, 'A') + "AQID" + pcm +
                    R"("})");
        else if (h.eleven)
            h.frame(std::string(R"({"type":"audio","audio_event":{"audio_base_64":")") + pcm + R"("}})");
        else if (h.gemini)
            h.frame(
                std::string(
                    R"({"serverContent":{"modelTurn":{"parts":[{"inlineData":{"mimeType":"audio/pcm;rate=24000","data":")") +
                pcm + R"("}}]}}})");
        else if (h.deepgram) {
            h.frame(R"({"type":"AgentStartedSpeaking"})");
            std::string raw;
            for (unsigned i = 0; i < blocks; ++i)
                raw.append("\1\0\2\0\3\0", 6);
            h.inbox->fragment(2, true, 0, raw.size(), raw.data(), raw.size());
        } else {
            h.frame(R"({"type":"response.created"})");
            h.frame(std::string(R"({"type":"response.output_audio.delta","delta":")") + pcm + R"("})");
        }
    };
    event(SC_CONTEXT_CREATED);
    assert(h.drawers == 3);
    if (manage) {
        for (bool absent : {true, false}) {
            h.withoutMatch = absent;
            h.methods.clear();
            start();
            tick(55);
            assert(h.inbox && !h.restOpen && h.audio);
            assert(h.methods == (absent ? std::vector<unsigned>{0, 1} : std::vector<unsigned>{0, 2, 1}));
            assert(h.created.find("set_emotion") == h.created.npos &&
                   h.created.find("playTone") == h.created.npos);
            stop();
            closed();
        }
        h.methods.clear();
        h.failRequest = 1;
        start();
        tick(4);
        closed();
        assert(h.methods == std::vector<unsigned>{0});
        h.failRequest = 0;
        start();
        tick(2);
        assert(h.restOpen);
        event(SC_CLOSE);
        closed();
        return 0;
    }
    h.network = 0;
    start();
    tick();
    h.ms += 90001;
    tick();
    closed();
    assert(!h.acquisitions);
    h.network = 1;
    h.busy = true;
    start();
    tick(2);
    closed();
    assert(!h.acquisitions);
    h.busy = false;
    h.failOpen = true;
    start();
    tick(2);
    closed();
    h.failOpen = false;
    start();
    tick(3);
    assert(h.inbox && !h.mic);
    h.ms += 30001;
    tick();
    closed();
    ready();
    for (unsigned turn = 0; turn < 2; ++turn) {
        const unsigned before = h.reads, drains = h.drains;
        h.played.clear();
        const unsigned blocks = turn == 0 ? 1 : 5000;
        replyAudio(blocks);
        tick(100);
        std::vector<uint8_t> expected;
        if (h.hume)
            expected = {0, 1, 2, 3};
        for (unsigned i = 0; i < blocks; ++i)
            expected.insert(expected.end(), {1, 0, 2, 0, 3, 0});
        assert(!h.mic && h.reads == before);
        if (!h.deepgram)
            assert(h.played == expected);
        h.frame(h.hume       ? R"({"type":"assistant_end"})"
                : h.eleven   ? R"({"type":"ping","ping_event":{"event_id":37}})"
                : h.gemini   ? R"({"serverContent":{"turnComplete":true}})"
                : h.deepgram ? R"({"type":"AgentAudioDone"})"
                             : R"({"type":"response.done"})");
        tick(5);
        assert(!h.mic && h.reads == before);
        const unsigned rate = h.hume ? 48000 : (h.deepgram || h.eleven) ? 16000 : 24000;
        expected.resize(expected.size() + rate / 2, 0);
        tick(50);
        assert(h.played == expected && h.drains == drains + 1 && h.mic && h.reads > before &&
               h.balloon == "Audio test: turn completed");
    }
    const size_t beforeTool = h.sent.size();
    if (h.gemini)
        h.frame(R"({"toolCall":{"functionCalls":[{"id":"no-tool","name":"playTone","args":{}}]}})");
    else if (h.deepgram)
        h.frame(
            R"({"type":"FunctionCallRequest","functions":[{"id":"no-tool","name":"arbitrary","arguments":"{}"}]})");
    else if (h.hume)
        h.frame(R"({"type":"tool_call","tool_call_id":"no-tool","name":"playTone","parameters":"{}"})");
    else if (h.eleven)
        h.frame(
            R"({"type":"client_tool_call","client_tool_call":{"tool_call_id":"no-tool","tool_name":"playTone","parameters":{}}})");
    else
        h.frame(
            R"({"type":"response.output_item.done","item":{"type":"function_call","call_id":"no-tool","name":"playTone","arguments":"{}"}})");
    tick(6);
    auto rejected = std::find_if(h.sent.begin() + beforeTool, h.sent.end(), [](const auto& packet) {
        return packet.find("tool_failed") != packet.npos && packet.find("no-tool") != packet.npos;
    });
    assert(rejected != h.sent.end() && h.lastEmotion == 0);
    replyAudio();
    stop();
    closed();
    const unsigned reads = h.reads, written = h.output;
    tick(3);
    assert(h.reads == reads && h.output == written);
    ready();
    h.ms += 90001;
    tick();
    closed();
    ready();
    h.inbox->finish(true);
    tick();
    closed();
    ready();
    event(SC_CLOSE);
    closed();
    std::printf("PASS %s: two PCM turns, cancellation, failure, deadline and reload cleanup\n", package);
    return 0;
}
