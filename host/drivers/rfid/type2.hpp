#pragma once
#include "../../../stackchan-idf/sdk/include/stackchan/rfid_abi.h"
#include <algorithm>
#include <cstring>
namespace stackchan::rfid {
inline bool same(const sc_rfid_card& a, const sc_rfid_card& b) {
    return a.length && a.length <= sizeof(a.uid) && a.length == b.length && a.sak == b.sak &&
           !std::memcmp(a.uid, b.uid, a.length);
}
inline bool ndefRecord(const uint8_t* bytes, unsigned size, sc_rfid_ndef& out) {
    unsigned pos = 0;
    out.kind = SC_NDEF_OTHER;
    out.size = 0;
    while (pos < size) {
        if (size - pos < 3)
            return false;
        unsigned flags = bytes[pos++], typeLength = bytes[pos++], payload = bytes[pos++];
        if (!(flags & 16)) {
            if (size - pos < 3 || payload)
                return false;
            payload = (unsigned(bytes[pos]) << 16) | (unsigned(bytes[pos + 1]) << 8) | bytes[pos + 2];
            pos += 3;
        }
        unsigned id = 0;
        if (flags & 8) {
            if (pos == size)
                return false;
            id = bytes[pos++];
        }
        if (typeLength + id > size - pos)
            return false;
        uint8_t type = typeLength ? bytes[pos] : 0;
        pos += typeLength + id;
        if (payload > size - pos)
            return false;
        if ((flags & 7) == 1 && typeLength == 1 && payload) {
            const auto* p = bytes + pos;
            if (type == 'U') {
                static constexpr const char* prefixes[]{"",
                                                        "http://www.",
                                                        "https://www.",
                                                        "http://",
                                                        "https://",
                                                        "tel:",
                                                        "mailto:",
                                                        "ftp://anonymous:anonymous@",
                                                        "ftp://ftp.",
                                                        "ftps://",
                                                        "sftp://",
                                                        "smb://",
                                                        "nfs://",
                                                        "ftp://",
                                                        "dav://",
                                                        "news:",
                                                        "telnet://",
                                                        "imap:",
                                                        "rtsp://",
                                                        "urn:",
                                                        "pop:",
                                                        "sip:",
                                                        "sips:",
                                                        "tftp:",
                                                        "btspp://",
                                                        "btl2cap://",
                                                        "btgoep://",
                                                        "tcpobex://",
                                                        "irdaobex://",
                                                        "file://",
                                                        "urn:epc:id:",
                                                        "urn:epc:tag:",
                                                        "urn:epc:pat:",
                                                        "urn:epc:raw:",
                                                        "urn:epc:",
                                                        "urn:nfc:"};
                if (p[0] >= sizeof(prefixes) / sizeof(*prefixes))
                    return false;
                auto prefix = prefixes[p[0]];
                unsigned count = std::strlen(prefix);
                if (count + payload - 1 > sizeof(out.text))
                    return false;
                std::memcpy(out.text, prefix, count);
                std::memcpy(out.text + count, p + 1, payload - 1);
                out.size = count + payload - 1;
                out.kind = SC_NDEF_URI;
                return true;
            }
            unsigned skip = 1 + (p[0] & 63);
            if (type == 'T' && !(p[0] & 128) && skip <= payload && payload - skip <= sizeof(out.text) &&
                out.kind != SC_NDEF_TEXT) {
                out.kind = SC_NDEF_TEXT;
                out.size = payload - skip;
                std::memcpy(out.text, p + skip, out.size);
            }
        }
        pos += payload;
        if (flags & 64)
            break;
    }
    return true;
}
template <class Tag> bool readNdef(Tag& tag, sc_rfid_ndef& out) {
    uint8_t bytes[512]{}, part[16]{};
    out.kind = SC_NDEF_EMPTY;
    out.size = 0;
    if (!tag.readPages(3, part))
        return false;
    if (part[0] != 0xe1 || (part[3] >> 4) != 0)
        return true;
    unsigned limit = std::min(unsigned(sizeof(bytes)), unsigned(part[2]) * 8);
    unsigned n = 0, pos = 0;
    auto available = [&](unsigned end) {
        if (end > limit)
            return false;
        while (n < end) {
            if (!tag.readPages(uint8_t(4 + n / 4), part))
                return false;
            unsigned chunk = std::min(16u, limit - n);
            std::memcpy(bytes + n, part, chunk);
            n += chunk;
        }
        return true;
    };
    while (pos < limit) {
        if (!available(pos + 1))
            return false;
        unsigned kind = bytes[pos++];
        if (!kind)
            continue;
        if (kind == 254)
            return true;
        if (!available(pos + 1))
            return false;
        unsigned size = bytes[pos++];
        if (size == 255) {
            if (!available(pos + 2))
                return false;
            size = 256u * bytes[pos] + bytes[pos + 1];
            pos += 2;
        }
        if (!available(pos + size))
            return false;
        if (kind == 3)
            return !size || ndefRecord(bytes + pos, size, out);
        pos += size;
    }
    return true;
}
template <class Tag> bool writeTestUri(Tag& tag) {
    static constexpr uint8_t tlv[]{3,   20,  0xd1, 1,   16,  'U', 4,   's', 't', 'a', 'c',  'k',
                                   '-', 'c', 'h',  'a', 'n', '.', 'c', 'o', 'm', '/', 0xfe, 0};
    uint8_t lock[16]{};
    if (!tag.readPages(2, lock) || lock[4] != 0xe1 || (lock[7] & 15) != 0 || lock[6] * 8 < sizeof(tlv))
        return false;
    for (unsigned page = 4; page < 4 + sizeof(tlv) / 4; ++page) {
        if (lock[2 + page / 8] & (1u << (page % 8)))
            return false;
    }
    uint8_t old[16]{};
    bool supported = false;
    for (unsigned base = 4; base < 10 && !supported; base += 4) {
        if (!tag.readPages(base, old))
            return false;
        for (unsigned i = 0; i < 16; ++i) {
            if (!old[i])
                continue;
            if (old[i] != 3 && old[i] != 254)
                return false;
            supported = true;
            break;
        }
    }
    if (!supported)
        return false;
    uint8_t empty[4]{3, 0, 254, 0};
    if (!tag.writePage(4, empty))
        return false;
    for (unsigned i = 4; i < sizeof(tlv); i += 4)
        if (!tag.writePage(4 + i / 4, tlv + i))
            return false;
    return tag.writePage(4, tlv);
}
} // namespace stackchan::rfid
