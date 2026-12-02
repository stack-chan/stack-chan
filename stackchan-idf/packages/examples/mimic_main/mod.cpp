#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
sc_dns_service service{"stackchan", "stackchan", "_http._tcp", 80};
bool publishing{}, sensing{};
float previousYaw{}, previousPitch{};
bool addAngle(Text key, float v) {
    if (!__builtin_isfinite(v) || v < -1000 || v > 1000)
        return false;
    char text[16], digits[11];
    unsigned n = 0, len = 0;
    if (v < 0) {
        text[n++] = '-';
        v = -v;
    }
    unsigned scaled = unsigned(v * 1000000.f + .5f), whole = scaled / 1000000, frac = scaled % 1000000;
    do {
        digits[len++] = char('0' + whole % 10);
        whole /= 10;
    } while (whole);
    while (len)
        text[n++] = digits[--len];
    text[n++] = '.';
    for (unsigned unit = 100000; unit; unit /= 10) {
        text[n++] = char('0' + frac / unit);
        frac %= unit;
    }
    return DnsSd::txt(service, key, {text, n}).isOk();
}
Status tick(StackchanContext& ctx) {
    auto& dns = ctx.connectivity.dnssd;
    if (!publishing) {
        auto lease = dns.claim("stackchan");
        if (lease.isErr()) {
            dns.close();
            return ctx.lifecycle.schedule(2000);
        }
        if (lease.value() == SC_DNS_CONFLICT)
            return dns.close();
        if (lease.value() == SC_DNS_PENDING)
            return ctx.lifecycle.schedule(100);
        service.txt_size = 0;
        DnsSd::txt(service, "yaw", "0.0");
        DnsSd::txt(service, "pitch", "0.0");
        if (dns.advertise(service).isErr()) {
            dns.close();
            return ctx.lifecycle.schedule(2000);
        }
        publishing = true;
    }
    if (!sensing)
        sensing = ctx.motion.beginPoseSensing().isOk();
    if (!sensing)
        return ctx.lifecycle.schedule(1000);
    auto pose = ctx.motion.getPose();
    if (pose.isOk()) {
        auto p = pose.value();
        if (previousYaw != p.yaw || previousPitch != p.pitch) {
            service.txt_size = 0;
            if (addAngle("yaw", p.yaw) && addAngle("pitch", p.pitch)) {
                if (dns.updateTXT(service).isOk()) {
                    previousYaw = p.yaw;
                    previousPitch = p.pitch;
                } else {
                    dns.close();
                    publishing = false;
                }
            }
        }
    }
    return ctx.lifecycle.schedule(100);
}
Status start(StackchanContext& ctx) {
    return ctx.lifecycle.schedule(100);
}
Status close(StackchanContext& ctx) {
    if (sensing)
        ctx.motion.setTorque(false);
    return ctx.connectivity.dnssd.close();
}
constexpr Mod mod{nullptr, start, nullptr, close, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
