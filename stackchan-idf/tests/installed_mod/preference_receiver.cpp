#include "../../../host/runtime/preference_receiver.hpp"
#include "../../../host/runtime/preference_storage.hpp"
#include "../../../host/runtime/setup_preferences.hpp"
#include <cassert>
#include <map>

int main() {
    stackchan::preferences::Receiver<48> receiver;
    unsigned changes{};
    auto receive = [&](uint32_t connection, uint64_t now, std::string_view fragment) {
        return receiver.receive(connection, now, fragment, [&](stackchan::JsonView document) {
            assert(document.field("prop").identifierEquals("ui.language"));
            assert(document.field("value").identifierEquals("ja"));
            ++changes;
        });
    };
    constexpr auto prefix = R"({"prop":"ui.language",)";
    constexpr auto suffix = R"("value":"ja"})";
    constexpr auto change = R"({"prop":"ui.language","value":"ja"})";
    receiver.open(100);
    receiver.connect(1);
    assert(receive(1, 101, prefix));
    receiver.connect(2);
    assert(!receive(1, 102, suffix));
    assert(receive(2, 103, suffix) && changes == 0);
    assert(receive(2, 3103, prefix));
    assert(receive(2, 6102, suffix) && changes == 1);
    assert(receive(2, 6200, prefix));
    assert(receive(2, 9200, suffix) && changes == 1);
    assert(receive(2, 13000, prefix));
    assert(!receive(2, 13001, change));
    assert(!receive(2, 13002, change) && changes == 1);
    assert(receive(2, 16000, change) && changes == 2);
    assert(receive(2, 300099, prefix));
    assert(!receive(2, 300100, suffix));
    receiver.close();
    assert(!receive(2, 300101, change));
    receiver.open(300102);
    receiver.connect(3);
    assert(receive(3, 300103, change) && changes == 3);

    // Reconnect may reuse the same ID before the fragment timeout. Only fragment isolation is checked here.
    assert(receive(3, 300104, prefix));
    receiver.close();
    receiver.open(300105);
    receiver.connect(3);
    assert(receive(3, 300106, suffix) && changes == 3);
    receiver.connect(3);
    assert(receive(3, 300107, change) && changes == 4);

    using namespace std::literals;
    constexpr auto batch =
        R"({"_batch":{"tts.port":false,"unknown":1,"ui.language":"en","tts.volume":0.5,"ui.language":"ja"}})"sv;
    unsigned writes = 0;
    auto visit = [&](auto key, auto value) {
        if (!writes)
            assert("ui.language"sv == key.property && value.identifierEquals("ja"));
        else
            assert("tts.volume"sv == key.property && value.equals("0.5"));
        ++writes;
        return true;
    };
    auto doc = stackchan::JsonView::parse(batch.data(), batch.size());
    stackchan::preferences::changes(doc, visit);
    assert(writes == 2);
    writes = 0;
    stackchan::preferences::changes(doc, [&](auto key, auto value) {
        visit(key, value);
        return false;
    });
    assert(writes == 1);

    stackchan::preferences::Storage<64> storage;
    unsigned commits{};
    std::string storedVolume;
    auto write = [&](unsigned op, uint8_t* data, size_t size) {
        assert(op == SC_PREF_SET);
        sc_preference header{};
        std::memcpy(&header, data, sizeof(header));
        assert(header.kind == SC_PREF_TEXT && size == sizeof(header) + header.length + 1);
        const auto* payload = reinterpret_cast<const char*>(data + sizeof(header));
        assert(payload[header.length] == 0);
        if (commits == 0) {
            assert("driver"sv == header.domain && "offsetPan"sv == header.key && "-2"sv == payload);
        } else {
            assert("tts"sv == header.domain && "volume"sv == header.key && "0.38"sv == payload);
            assert(stackchan::volume::percent(payload, header.length) == 38);
            storedVolume = payload;
        }
        ++commits;
        return SC_OK;
    };
    constexpr auto web = R"({"_batch":{"driver.offsetPan":"-2","tts.volume":"0.375"}})"sv;
    constexpr auto numeric = R"({"prop":"tts.volume","value":3.75e-1})"sv;
    for (auto input : {web, numeric})
        stackchan::preferences::changes(stackchan::JsonView::parse(input.data(), input.size()),
                                        [&](auto key, auto value) { return storage.set(key, value, write) == SC_OK; });
    assert(commits == 3);
    auto read = [&](unsigned op, uint8_t* data, size_t size) {
        sc_preference header{};
        std::memcpy(&header, data, sizeof(header));
        assert(op == SC_PREF_GET && size > sizeof(header) + storedVolume.size());
        assert("tts"sv == header.domain && "volume"sv == header.key);
        header.kind = SC_PREF_TEXT;
        header.length = storedVolume.size();
        std::memcpy(data, &header, sizeof(header));
        std::memcpy(data + sizeof(header), storedVolume.c_str(), storedVolume.size() + 1);
        return SC_OK;
    };
    std::string result;
    assert(storage.get({"tts.volume", true}, read, result) == SC_OK && result == R"("0.38")");
    using namespace stackchan::preferences;
    auto missing = [](const Key&, std::string&) { return SC_UNAVAILABLE; };
    auto offline = [](bool, std::string&) { return false; };
    std::map<std::string, std::string> actual;
    for (const auto& key : keys) {
        if (effectiveValue(key, "board", true, missing, offline, result))
            actual.emplace(key.property, result);
        assert(readOnly(key.property, "board") == (key.property == "driver.type"sv));
    }
    const std::map<std::string, std::string> original{{"driver.type", R"("m5stackchan")"},
                                                      {"driver.offsetPan", "0"},
                                                      {"driver.offsetTilt", "0"},
                                                      {"tts.type", R"("stackchan-voice")"},
                                                      {"tts.speed", "100"},
                                                      {"tts.voice", R"("normal")"},
                                                      {"tts.volume", "0.1"},
                                                      {"time.timezone", R"("tokyo")"}};
    assert(actual == original);
    auto stored = [](const Key&, std::string& out) {
        out = R"("scservo")";
        return SC_OK;
    };
    const Key type{"driver.type", false};
    assert(effectiveValue(type, "none", true, stored, offline, result) && result == R"("none")");
    assert(effectiveValue(type, "preferences", false, missing, offline, result) && result == R"("none")");
    assert(effectiveValue(type, "preferences", true, stored, offline, result) && result == R"("scservo")");
    assert(!readOnly("driver.type", "preferences"));
    auto credentials = [](bool password, std::string& out) {
        out = password ? "test-only" : "fixture \"AP\"";
        return true;
    };
    assert(effectiveValue({"wifi.ssid", false}, "board", true, stored, credentials, result) &&
           result == R"("fixture \"AP\"")");
    assert(effectiveValue({"wifi.password", false}, "board", true, stored, credentials, result) &&
           result == R"("test-only")");
    assert(!effectiveValue({"wifi.ssid", false}, "board", true, stored, offline, result));
    auto migrated = [](const Key& key, std::string& out) {
        if (key.property != "renderer.type"sv)
            return SC_UNAVAILABLE;
        out = R"("simple")";
        return SC_OK;
    };
    assert(effectiveValue({"ui.type", false}, "board", true, migrated, offline, result) &&
           result == R"("simple")");
}
