#include "../../../host/runtime/preference_receiver.hpp"
#include <cassert>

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

    using namespace std::literals;
    constexpr auto batch =
        R"({"_batch":{"tts.port":"bad","unknown":1,"ui.language":"en","tts.volume":0.5,"ui.language":"ja"}})"sv;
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
}
