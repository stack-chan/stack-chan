#include "mod_slots.hpp"
#include "../core/mod/package.hpp"
#include <cstdio>
#include <cstdlib>

namespace stackchan::mod_loader {
static package::Slot inspect(const SlotReader& slot, Checksum checksum) {
    uint8_t header[package::headerBytes]{};
    if (!slot.handle)
        return {package::Condition::absent};
    if (slot.size < sizeof(header) || !slot.read(slot.handle, 0, header, sizeof(header)))
        return {package::Condition::unreadable};
    return package::inspect(header, slot.size, checksum(header, 16));
}
Installed loadSlots(Module& module, Dispatch dispatch, void* context, StartCandidate start,
                    BootReport* report, const SlotReader (&readers)[2], Checksum checksum) {
    module.close();
    const package::Slot slots[]{inspect(readers[0], checksum), inspect(readers[1], checksum)};
    if (report)
        *report = {};
    const auto reject = [&](unsigned index, const char* why) {
        if (why != module.error())
            module.fail(why);
        if (report) {
            auto& text = report->reason[index];
            std::snprintf(text.data(), text.size(), "%.*s", int(text.size() - 1), why);
        }
    };
    const unsigned first = package::first(slots[0], slots[1]);
    if (report && slots[first].condition == package::Condition::valid) {
        report->preferredSlot = first;
        report->generation = slots[first].generation;
    }
    for (unsigned index : {first, 1U - first}) {
        const auto& slot = slots[index];
        if (const char* why = package::reason(slot.condition)) {
            reject(index, why);
            continue;
        }
        auto* bytes = static_cast<uint8_t*>(std::malloc(slot.length));
        if (!bytes) {
            reject(index, "no memory for bytecode");
            continue;
        }
        const auto& reader = readers[index];
        const bool readable = reader.read(reader.handle, package::headerBytes, bytes, slot.length);
        if (!readable || checksum(bytes, slot.length) != slot.checksum) {
            std::free(bytes);
            reject(index, readable ? "payload checksum" : "payload read failed");
            continue;
        }
        const bool opened = module.open(bytes, slot.length, dispatch, context);
        module.ownedBytes_ = bytes;
        const char* why = opened
                              ? (start ? start(context, index ? "mod_b" : "mod_a", slot.generation) : nullptr)
                              : module.error();
        if (!why)
            return Installed::loaded;
        reject(index, why);
        module.close();
    }
    return slots[0].condition == package::Condition::empty && slots[1].condition == package::Condition::empty
               ? Installed::empty
               : Installed::invalid;
}
} // namespace stackchan::mod_loader
