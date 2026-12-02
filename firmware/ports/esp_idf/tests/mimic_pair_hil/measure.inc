const int yl = rawPosition(-100, axes_.yaw), yh = rawPosition(100, axes_.yaw);
const int pl = rawPosition(-100, axes_.pitch), ph = rawPosition(100, axes_.pitch);
struct Reading { int y, p; };
auto read = [&]() -> Reading {
    auto y = yaw_.read_present_position();
    if (!y) return {-1, -1};
    auto p = pitch_.read_present_position();
    return {int(*y), p ? int(*p) : -1};
};
auto inside = [&](Reading r) { return yl <= r.y && r.y <= yh && pl <= r.p && r.p <= ph; };
auto distance = [](Reading a, Reading b) { return std::max(std::abs(a.y-b.y), std::abs(a.p-b.p)); };
const Reading origin = read(), requested{int(goal->yaw), int(goal->pitch)};
Reading current = origin;
bool enabled = false;
auto stage = [&](Reading target, int ms) {
    if (!inside(current) || !inside(target) || distance(current,target) > 12) return false;
    if (!yaw_.write_goal_position(target.y, ms, 0) || !pitch_.write_goal_position(target.p, ms, 0))
        return false;
    if (!enabled)
        enabled = torque(yaw_, scs_servo::kYawId, true) && torque(pitch_, scs_servo::kPitchId, true);
    return enabled;
};
auto observe = [&](Reading start, Reading target) {
    current = read();
    return inside(current) &&
        current.y >= std::min(start.y,target.y)-3 && current.y <= std::max(start.y,target.y)+3 &&
        current.p >= std::min(start.p,target.p)-3 && current.p <= std::max(start.p,target.p)+3;
};
auto align = [&](int phase, Reading dest) {
    for (int step = 0; distance(current,dest) > 3 && step < 128; ++step) {
        const Reading start = current;
        const Reading target{current.y + std::clamp(dest.y-current.y,-10,10),
                             current.p + std::clamp(dest.p-current.p,-10,10)};
        if (!stage(target,250)) return false;
        for (int sample = 0; sample < 14; ++sample) {
            vTaskDelay(pdMS_TO_TICKS(20)+1);
            if (!observe(start,target)) return false;
        }
        ESP_LOGI("mimic-hil","align phase=%d step=%d from=%d,%d target=%d,%d actual=%d,%d",
                 phase,step,start.y,start.p,target.y,target.p,current.y,current.p);
        if (distance(current,target)>3 || distance(current,dest)>=distance(start,dest)) return false;
    }
    return distance(current,dest)<=3;
};
auto staging = [](int src, int target, int lo, int hi) {
    return std::clamp(target + std::clamp(src-target,-8,8),lo+9,hi-9);
};
bool safe = inside(current) && inside(requested) && yh-yl>=18 && ph-pl>=18;
ESP_LOGI("mimic-hil","origin=%d,%d", origin.y,origin.p);
if (safe && distance(current,requested)>12) {
    Reading dest{staging(current.y,requested.y,yl,yh),staging(current.p,requested.p,pl,ph)};
    safe = align(0,dest);
}
const Reading pre = current;
safe = safe && distance(pre,requested)<=12;
ESP_LOGI("mimic-hil","gate safe=%d pre=%d,%d goal=%u,%u limits=%d,%d,%d,%d",
         safe,pre.y,pre.p,unsigned(goal->yaw),unsigned(goal->pitch),yl,yh,pl,ph);
bool written = safe && stage(requested,goal->timeMs);
for (unsigned i = 0; written && i < 10; ++i) {
    vTaskDelay(pdMS_TO_TICKS(20)+1);
    written = observe(pre,requested);
    ESP_LOGI("mimic-hil","sample=%u ok=%d raw=%d,%d", i,written,current.y,current.p);
}
written = written && distance(current,requested)<=3 && align(1,origin);
ESP_LOGI("mimic-hil","resting=%d,%d",current.y,current.p);
const bool yawOff = torque(yaw_,scs_servo::kYawId,false);
const bool pitchOff = torque(pitch_,scs_servo::kPitchId,false);
powered_ = !power(false);
written = written && yawOff && pitchOff && !powered_;
ESP_LOGI("mimic-hil","released=%d result=%d",yawOff && pitchOff && !powered_,written);
