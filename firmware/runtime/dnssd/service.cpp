#include "dnssd/service.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>
namespace stackchan::dnssd {
namespace {
using SV = std::string_view;
bool asciiEq(char a, char b) {
    auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
    return fold(a) == fold(b);
}
bool equals(SV a, SV b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), asciiEq);
}
template <size_t N> bool bounded(const char (&s)[N]) {
    return std::memchr(s, 0, N);
}
bool single(SV s) {
    return !s.empty() && s.size() <= 63 && s.find('.') == s.npos;
}
bool type(SV s) {
    auto cut = s.find('.');
    if (cut == s.npos || s[0] != '_' || cut < 2 || cut > 16)
        return false;
    auto protocol = s.substr(cut);
    return protocol == "._tcp" || protocol == "._udp";
}
bool validTxt(const uint8_t* b, size_t n) {
    size_t p = 0;
    while (p < n) {
        unsigned len = b[p++];
        if (len > n - p)
            return false;
        p += len;
    }
    return true;
}
struct Names {
    char host[75]{}, type[76]{}, instance[142]{};
    explicit Names(const sc_dns_service& s) {
        std::snprintf(host, sizeof(host), "%s.local", s.host);
        std::snprintf(type, sizeof(type), "%s.local", s.type);
        std::snprintf(instance, sizeof(instance), "%s.%s", s.name, type);
    }
};
uint16_t word(const uint8_t* p) {
    return (uint16_t(p[0]) << 8) | p[1];
}
struct Writer {
    Datagram d;
    void u8(unsigned n) {
        if (d.used < d.bytes.size())
            d.bytes[d.used++] = n;
    }
    void u16(unsigned n) {
        u8(n >> 8);
        u8(n);
    }
    void u32(uint32_t n) {
        u16(n >> 16);
        u16(n);
    }
    void name(SV s) {
        while (!s.empty()) {
            auto end = s.find('.');
            auto label = s.substr(0, end);
            u8(label.size());
            for (char c : label)
                u8(c);
            if (end == s.npos)
                break;
            s.remove_prefix(end + 1);
        }
        u8(0);
    }
    void header(uint16_t flags, int questions, int answers, int authority) {
        u16(0);
        u16(flags);
        u16(questions);
        u16(answers);
        u16(authority);
        u16(0);
    }
    void q(SV owner, int t) {
        name(owner);
        u16(t);
        u16(1);
    }
    template <class F> void rr(SV owner, int t, uint32_t ttl, F body) {
        name(owner);
        u16(t);
        u16(t == 12 ? 1 : 0x8001);
        u32(ttl);
        auto offset = d.used;
        u16(0);
        body();
        auto n = d.used - offset - 2;
        d.bytes[offset] = n >> 8;
        d.bytes[offset + 1] = n;
    }
};
struct Reader {
    const uint8_t* b;
    size_t n, pos;
    bool name(char (&out)[256]) {
        size_t at = pos, used = 0;
        unsigned labels = 0;
        bool jumped = false;
        while (at < n && ++labels <= 128) {
            size_t start = at;
            uint8_t len = b[at++];
            if ((len & 0xc0) == 0xc0) {
                if (at >= n)
                    return false;
                size_t target = ((len & 63u) << 8) | b[at++];
                if (target >= start)
                    return false;
                if (!jumped)
                    pos = at;
                jumped = true;
                at = target;
                continue;
            }
            if (!len) {
                if (!jumped)
                    pos = at;
                out[used] = 0;
                return true;
            }
            if (len > 63 || len > n - at || len + used + 1 >= sizeof(out))
                return false;
            if (used)
                out[used++] = '.';
            for (unsigned i = 0; i < len; ++i) {
                if (!b[at] || b[at] == '.')
                    return false;
                out[used++] = b[at++];
            }
        }
        return false;
    }
};
} // namespace
bool Service::beginClaim(const char* h, Ip ip, int64_t firstProbeMs) {
    if (!h || !single(h))
        return false;
    if (*host_)
        return equals(h, host_) && ip_ == ip;
    std::memcpy(host_, h, std::strlen(h) + 1);
    ip_ = ip;
    nextProbeMs_ = firstProbeMs;
    return true;
}
uint32_t Service::claimState() const {
    return conflict_ ? SC_DNS_CONFLICT : claimed_ ? SC_DNS_READY : SC_DNS_PENDING;
}
bool Service::probeDue(int64_t nowMs) {
    if (!*host_ || claimed_ || conflict_ || nowMs < nextProbeMs_)
        return false;
    if (probesSent_ == 3) {
        claimed_ = true;
        return false;
    }
    ++probesSent_;
    nextProbeMs_ = nowMs + 250;
    return true;
}
bool Service::advertise(const sc_dns_service& s) {
    if (!claimed_ || !bounded(s.host) || !equals(s.host, host_) || !bounded(s.name) || !single(s.name) ||
        !bounded(s.type) || !type(s.type) || !s.port || s.txt_size > sizeof(s.txt) ||
        !validTxt(s.txt, s.txt_size))
        return false;
    ad_ = s;
    return true;
}
bool Service::update(const sc_dns_service& s) {
    if (!published() || s.txt_size > sizeof(s.txt) || !validTxt(s.txt, s.txt_size))
        return false;
    ad_.txt_size = s.txt_size;
    std::memcpy(ad_.txt, s.txt, s.txt_size);
    return true;
}
bool Service::discover(const sc_dns_service& s) {
    if (!bounded(s.name) || !single(s.name) || !bounded(s.type) || !type(s.type))
        return false;
    watch_ = {};
    std::memcpy(watch_.name, s.name, sizeof(watch_.name));
    std::memcpy(watch_.type, s.type, sizeof(watch_.type));
    latest_ = watch_;
    fresh_ = found_ = false;
    return true;
}
bool Service::next(sc_dns_service& out) {
    if (!fresh_)
        return false;
    out = latest_;
    fresh_ = false;
    return true;
}
Datagram Service::query() const {
    Writer w;
    if (*watch_.type) {
        Names names(watch_);
        w.header(0, 1, 0, 0);
        w.q(names.type, 12);
    }
    return w.d;
}
Datagram Service::probe() const {
    Writer w;
    if (*host_) {
        char fq[72];
        std::snprintf(fq, sizeof(fq), "%s.local", host_);
        w.header(0, 1, 0, 1);
        w.q(fq, 255);
        w.rr(fq, 1, 120, [&] {
            for (auto x : ip_)
                w.u8(x);
        });
    }
    return w.d;
}
Datagram Service::announce(uint32_t ttl) const {
    Writer w;
    if (published()) {
        Names names(ad_);
        w.header(0x8400, 0, 4, 0);
        w.rr(names.type, 12, ttl, [&] { w.name(names.instance); });
        w.rr(names.instance, 33, ttl, [&] {
            w.u16(0);
            w.u16(0);
            w.u16(ad_.port);
            w.name(names.host);
        });
        w.rr(names.instance, 16, ttl, [&] {
            if (!ad_.txt_size)
                w.u8(0);
            else
                for (unsigned i = 0; i < ad_.txt_size; ++i)
                    w.u8(ad_.txt[i]);
        });
        w.rr(names.host, 1, ttl, [&] {
            for (auto x : ip_)
                w.u8(x);
        });
    }
    return w.d;
}
bool Service::receive(const uint8_t* b, size_t n) {
    if (!b || n < 12 || (word(b + 2) & 0x780f))
        return false;
    bool answer = word(b + 2) & 0x8000, reply = false;
    unsigned q = word(b + 4), rr = unsigned(word(b + 6)) + word(b + 8) + word(b + 10);
    if (q + rr > 150)
        return false;
    Reader r{b, n, 12};
    char name[256], target[256], host[72];
    std::snprintf(host, sizeof(host), "%s.local", host_);
    Names advertising(ad_), watching(watch_);
    for (unsigned i = 0; i < q; ++i) {
        if (!r.name(name) || n - r.pos < 4)
            return false;
        auto t = word(b + r.pos);
        auto cls = word(b + r.pos + 2) & 0x7fff;
        r.pos += 4;
        if (!answer && cls == 1 && published())
            reply |= (equals(name, advertising.type) && (t == 12 || t == 255)) ||
                     (equals(name, advertising.instance) && (t == 33 || t == 16 || t == 255)) ||
                     (equals(name, host) && (t == 1 || t == 255));
    }
    auto candidate = latest_;
    bool changed = false, seen = found_;
    for (unsigned i = 0; i < rr; ++i) {
        if (!r.name(name) || n - r.pos < 10)
            return false;
        auto t = word(b + r.pos);
        auto cls = word(b + r.pos + 2) & 0x7fff;
        bool live = word(b + r.pos + 4) || word(b + r.pos + 6);
        size_t bytes = word(b + r.pos + 8);
        r.pos += 10;
        if (n - r.pos < bytes)
            return false;
        size_t end = r.pos + bytes;
        if (cls == 1 && live && *host_ && equals(name, host) && t == 1 && bytes == 4 &&
            std::memcmp(ip_.data(), b + r.pos, 4)) {
            if (answer ||
                (!claimed_ && std::lexicographical_compare(ip_.begin(), ip_.end(), b + r.pos, b + end))) {
                conflict_ = true;
                claimed_ = false;
            }
        }
        if (answer && cls == 1 && *watch_.type && equals(name, watching.instance)) {
            if (!live) {
                seen = false;
                candidate = watch_;
            } else if (t == 33 && bytes >= 7) {
                candidate.port = word(b + r.pos + 4);
                r.pos += 6;
                if (!r.name(target) || r.pos != end)
                    return false;
                std::string_view h(target);
                if (h.size() > 6 && equals(h.substr(h.size() - 6), ".local") &&
                    h.size() - 6 < sizeof(candidate.host)) {
                    std::memcpy(candidate.host, h.data(), h.size() - 6);
                    candidate.host[h.size() - 6] = 0;
                    seen = true;
                }
            } else if (t == 16 && bytes <= sizeof(candidate.txt) && validTxt(b + r.pos, bytes)) {
                changed |= candidate.txt_size != bytes || std::memcmp(candidate.txt, b + r.pos, bytes);
                candidate.txt_size = bytes;
                std::memcpy(candidate.txt, b + r.pos, bytes);
            }
        }
        r.pos = end;
    }
    if (seen && candidate.txt_size &&
        (!found_ || changed || std::memcmp(&candidate, &latest_, sizeof(candidate))))
        fresh_ = true;
    if (!seen)
        fresh_ = false;
    latest_ = candidate;
    found_ = seen;
    return reply;
}
} // namespace stackchan::dnssd
