#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
sc_dns_service service{"", "stackchan", "_http._tcp"};
bool discovering{}, torque{};
bool parse(Text value, float& out) {
    unsigned i = 0;
    double number = 0, scale = 1;
    unsigned digits = 0;
    if (!value.size)
        return false;
    bool negative = value.data[i] == '-';
    if (negative || value.data[i] == '+')
        ++i;
    while (i < value.size && value.data[i] >= '0' && value.data[i] <= '9') {
        number = number * 10 + value.data[i++] - '0';
        ++digits;
    }
    if (i < value.size && value.data[i] == '.') {
        ++i;
        while (i < value.size && value.data[i] >= '0' && value.data[i] <= '9') {
            scale *= .1;
            number += (value.data[i++] - '0') * scale;
            ++digits;
        }
    }
    if (!digits)
        return false;
    if (i < value.size && (value.data[i] == 'e' || value.data[i] == 'E')) {
        ++i;
        bool down = i < value.size && value.data[i] == '-';
        if (down || (i < value.size && value.data[i] == '+'))
            ++i;
        unsigned exp = 0, first = i;
        while (i < value.size && value.data[i] >= '0' && value.data[i] <= '9' && exp <= 320)
            exp = exp * 10 + value.data[i++] - '0';
        if (i == first || exp > 320)
            return false;
        while (exp--)
            number *= down ? .1 : 10;
    }
    out = negative ? -number : number;
    return i == value.size && __builtin_isfinite(out);
}
Status tick(StackchanContext& ctx) {
    auto& dns = ctx.connectivity.dnssd;
    if (!discovering)
        discovering = dns.discover(service).isOk();
    if (discovering && dns.next(service).isOk() &&
        __builtin_memcmp(service.name, "stackchan", sizeof("stackchan")) == 0) {
        float yaw, pitch;
        if (parse(DnsSd::getTXT(service, "yaw"), yaw) && parse(DnsSd::getTXT(service, "pitch"), pitch)) {
            if (!torque)
                torque = ctx.motion.setTorque(true).isOk();
            if (torque)
                ctx.motion.setPose({yaw, pitch, 0, .1f});
        }
    }
    return ctx.lifecycle.schedule(discovering ? 50 : 1000);
}
Status start(StackchanContext& ctx) {
    return ctx.lifecycle.schedule(50);
}
Status close(StackchanContext& ctx) {
    if (torque)
        ctx.motion.setTorque(false);
    return ctx.connectivity.dnssd.close();
}
constexpr Mod mod{nullptr, start, nullptr, close, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
