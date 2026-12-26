// Keyframe animation of 3D scenes and their skins (shapoco::gfx3d::rig)

#include "shapoco/gfx3d/rig.hpp"

#include <cmath>
#include <cstring>

// SHAPOGFX3D_RIG 0 removes the animation: Instance::init() fails and the
// rest does nothing
#ifndef SHAPOGFX3D_RIG
#define SHAPOGFX3D_RIG 1
#endif

namespace shapoco::gfx3d::rig {

namespace {

constexpr uint16_t NO_PARENT = 0xFFFF;
constexpr uint8_t MARK_T = 1, MARK_R = 2, MARK_S = 4;

inline uintptr_t alignUp(uintptr_t p, uintptr_t a) {
  return (p + a - 1) & ~(a - 1);
}

// The node's index in the scene's table, -1 if it is not there
int indexOf(const Scene &scene, const Node *node) {
  for (int i = 0; i < scene.nodeCount; i++) {
    if (scene.nodes[i] == node) return i;
  }
  return -1;
}

// Whether node i has a skin that no node before it has
bool firstOfSkin(const Scene &scene, int i) {
  const Node *n = scene.nodes[i];
  if (!n || !n->skin) return false;
  for (int j = 0; j < i; j++) {
    if (scene.nodes[j] && scene.nodes[j]->skin == n->skin) return false;
  }
  return true;
}

// The distinct skins of the scene's nodes, in the order of the nodes (out
// may be nullptr: counted only)
int collectSkins(const Scene &scene, const Skin **out) {
  int count = 0;
  for (int i = 0; i < scene.nodeCount; i++) {
    if (!firstOfSkin(scene, i)) continue;
    if (out) out[count] = scene.nodes[i]->skin;
    count++;
  }
  return count;
}

// The joints of all of them
int jointsOf(const Scene &scene) {
  int joints = 0;
  for (int i = 0; i < scene.nodeCount; i++) {
    if (firstOfSkin(scene, i)) joints += scene.nodes[i]->skin->jointCount;
  }
  return joints;
}

struct Layout {
  size_t locals, worlds, joints, skins, parents, order, marks, total;
};

Layout layoutOf(const Scene &scene) {
  const size_t n = scene.nodeCount;
  Layout l;
  size_t p = 0;
  l.locals = p;
  p += n * sizeof(NodeTRS);
  l.worlds = p = alignUp(p, alignof(mat4f));
  p += n * sizeof(mat4f);
  l.joints = p;
  p += (size_t)jointsOf(scene) * sizeof(mat4f);
  l.skins = p = alignUp(p, alignof(const Skin *));
  p += (size_t)collectSkins(scene, nullptr) * sizeof(const Skin *);
  l.parents = p;
  p += n * sizeof(uint16_t);
  l.order = p;
  p += n * sizeof(uint16_t);
  l.marks = p;
  p += n;
  l.total = alignUp(p, 4);
  return l;
}

// --- Quaternions (x, y, z, w) ------------------------------------------------

inline void quatMul(const float a[4], const float b[4], float out[4]) {
  const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
  const float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
  const float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
  const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
  out[0] = x;
  out[1] = y;
  out[2] = z;
  out[3] = w;
}

inline void quatNormalize(float q[4]) {
  const float l2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
  if (l2 <= 0.0f) {
    q[0] = q[1] = q[2] = 0.0f;
    q[3] = 1.0f;
    return;
  }
  const float k = 1.0f / std::sqrt(l2);
  for (int i = 0; i < 4; i++) q[i] *= k;
}

// a + (b - a) t along the shorter way, normalized (nlerp: for keys a
// fraction of a turn apart, as sampled animations have, the same as slerp
// to within a fraction of a degree)
inline void quatMix(const float a[4], const float b[4], float t, float out[4]) {
  const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
  const float s = d < 0.0f ? -t : t;
  const float u = 1.0f - t;
  for (int i = 0; i < 4; i++) out[i] = a[i] * u + b[i] * s;
  quatNormalize(out);
}

inline void quatOf(const Quat16 &k, float out[4]) {
  out[0] = k.x * QUAT16_SCALE;
  out[1] = k.y * QUAT16_SCALE;
  out[2] = k.z * QUAT16_SCALE;
  out[3] = k.w * QUAT16_SCALE;
}

inline vec3f mix3(const vec3f &a, const vec3f &b, float t) {
  return a + (b - a) * t;
}

// T * R * S
mat4f compose(const NodeTRS &t) {
  mat4f m = mat4f::fromQuaternion(t.rotation[0], t.rotation[1],
                                  t.rotation[2], t.rotation[3]);
  const float s[3] = {t.scale.x, t.scale.y, t.scale.z};
  for (int c = 0; c < 3; c++) {
    for (int r = 0; r < 3; r++) m.m[c * 4 + r] *= s[c];
  }
  m.m[12] = t.translation.x;
  m.m[13] = t.translation.y;
  m.m[14] = t.translation.z;
  return m;
}

// a * b for affine matrices (the bottom rows 0, 0, 0, 1)
mat4f mulAffine(const mat4f &a, const mat4f &b) {
  mat4f r;
  for (int c = 0; c < 4; c++) {
    for (int k = 0; k < 3; k++) {
      r.m[c * 4 + k] = a.m[k] * b.m[c * 4] + a.m[4 + k] * b.m[c * 4 + 1] +
                       a.m[8 + k] * b.m[c * 4 + 2];
    }
    r.m[c * 4 + 3] = c == 3 ? 1.0f : 0.0f;
  }
  r.m[12] += a.m[12];
  r.m[13] += a.m[13];
  r.m[14] += a.m[14];
  return r;
}

// --- Sampling ----------------------------------------------------------------

// The animation's time in ticks at `seconds`
float ticksAt(const Animation &anim, float seconds, bool loop) {
  float t = seconds * (float)anim.rate;
  if (!(t == t)) t = 0.0f;  // NaN
  const float d = (float)anim.duration;
  if (d <= 0.0f) return 0.0f;
  if (loop) {
    t -= std::floor(t / d) * d;
    if (t >= d) t = 0.0f;
  } else {
    t = t < 0.0f ? 0.0f : (t > d ? d : t);
  }
  return t;
}

// The key at or before t and the fraction towards the next (0 at the ends
// and for STEP)
int keyAt(const Channel &c, float t, float &frac) {
  frac = 0.0f;
  const int n = c.keyCount;
  if (t <= (float)c.times[0]) return 0;
  if (t >= (float)c.times[n - 1]) return n - 1;
  int lo = 0, hi = n - 1;  // times[lo] <= t < times[hi]
  while (hi - lo > 1) {
    const int mid = (lo + hi) >> 1;
    if ((float)c.times[mid] <= t) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  if (c.interpolation == Interpolation::LINEAR) {
    const float t0 = (float)c.times[lo], t1 = (float)c.times[hi];
    frac = (t - t0) / (t1 - t0);
  }
  return lo;
}

vec3f sampleVec3(const Channel &c, float t) {
  float f;
  const int k = keyAt(c, t, f);
  const vec3f *v = (const vec3f *)c.values;
  return f > 0.0f ? mix3(v[k], v[k + 1], f) : v[k];
}

void sampleQuat(const Channel &c, float t, float out[4]) {
  float f;
  const int k = keyAt(c, t, f);
  const Quat16 *v = (const Quat16 *)c.values;
  float a[4];
  quatOf(v[k], a);
  if (f > 0.0f) {
    float b[4];
    quatOf(v[k + 1], b);
    quatMix(a, b, f, out);
  } else {
    for (int i = 0; i < 4; i++) out[i] = a[i];
    quatNormalize(out);
  }
}

bool usable(const Channel &c, const Scene &scene) {
  return c.times && c.values && c.keyCount > 0 && c.node < scene.nodeCount &&
         scene.nodes[c.node] && scene.nodes[c.node]->trs &&
         c.path != Path::WEIGHTS;
}

}  // namespace

uint32_t sceneSignature(const Scene &scene) {
  uint32_t h = 0x811C9DC5u;
  for (int i = 0; i < scene.nodeCount; i++) {
    const Node *n = scene.nodes[i];
    const char *s = n && n->name ? n->name : "";
    for (; *s; s++) {
      h ^= (uint8_t)*s;
      h *= 0x01000193u;
    }
    h *= 0x01000193u;  // the zero byte
  }
  return h;
}

float durationOf(const Animation &anim) {
  return anim.rate ? (float)anim.duration / (float)anim.rate : 0.0f;
}

size_t Instance::bytes(const Scene &scene) {
  return layoutOf(scene).total + 8;  // + alignment of the memory
}

bool Instance::init(const Scene &scene, void *memory, size_t size) {
  *this = Instance();
#if !SHAPOGFX3D_RIG
  (void)scene, (void)memory, (void)size;
  return false;
#else
  if (!memory || !scene.nodes || scene.nodeCount == 0) return false;
  const Layout l = layoutOf(scene);
  const uintptr_t base = alignUp((uintptr_t)memory, 8);
  if (base + l.total > (uintptr_t)memory + size) return false;
  const int n = scene.nodeCount;
  locals_ = (NodeTRS *)(base + l.locals);
  worlds_ = (mat4f *)(base + l.worlds);
  joints_ = (mat4f *)(base + l.joints);
  skins_ = (const Skin **)(base + l.skins);
  parents_ = (uint16_t *)(base + l.parents);
  order_ = (uint16_t *)(base + l.order);
  marks_ = (uint8_t *)(base + l.marks);
  nodeCount_ = n;
  skinCount_ = collectSkins(scene, skins_);

  // The parents, then the order: the nodes reachable from the roots, each
  // after its parent (a node met twice keeps its first place)
  for (int i = 0; i < n; i++) parents_[i] = NO_PARENT;
  for (int i = 0; i < n; i++) {
    const Node *p = scene.nodes[i];
    if (!p) continue;
    for (int c = 0; c < p->childCount; c++) {
      const int k = indexOf(scene, p->children[c]);
      if (k >= 0 && k != i && parents_[k] == NO_PARENT) parents_[k] = (uint16_t)i;
    }
  }
  int count = 0;
  for (int r = 0; r < scene.rootCount; r++) {
    const int k = indexOf(scene, scene.roots[r]);
    if (k < 0) continue;
    parents_[k] = NO_PARENT;
    bool seen = false;
    for (int j = 0; j < count && !seen; j++) seen = order_[j] == k;
    if (!seen) order_[count++] = (uint16_t)k;
  }
  for (int head = 0; head < count; head++) {  // breadth first
    const Node *p = scene.nodes[order_[head]];
    for (int c = 0; c < p->childCount; c++) {
      const int k = indexOf(scene, p->children[c]);
      if (k < 0 || parents_[k] != order_[head]) continue;
      bool seen = false;
      for (int j = 0; j < count && !seen; j++) seen = order_[j] == k;
      if (!seen && count < n) order_[count++] = (uint16_t)k;
    }
  }
  orderCount_ = count;
  signature_ = sceneSignature(scene);
  scene_ = &scene;
  poseBind();
  update();
  return true;
#endif
}

void Instance::deinit() { *this = Instance(); }

int Instance::nodeIndex(const char *name) const {
  if (!scene_ || !name) return -1;
  for (int i = 0; i < nodeCount_; i++) {
    const Node *n = scene_->nodes[i];
    if (n && n->name && std::strcmp(n->name, name) == 0) return i;
  }
  return -1;
}

void Instance::poseBind() {
  if (!scene_) return;
  for (int i = 0; i < nodeCount_; i++) {
    const Node *n = scene_->nodes[i];
    if (n && n->trs) {
      locals_[i] = *n->trs;
    } else {
      locals_[i] = NodeTRS{{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};
    }
  }
}

bool Instance::pose(const Animation &anim, float seconds, bool loop) {
  if (!scene_) return false;
  if (anim.signature && anim.signature != signature_) return false;
  poseBind();
  const float t = ticksAt(anim, seconds, loop);
  for (int i = 0; i < anim.channelCount; i++) {
    const Channel &c = anim.channels[i];
    if (!usable(c, *scene_)) continue;
    NodeTRS &l = locals_[c.node];
    switch (c.path) {
      case Path::TRANSLATION:
        l.translation = sampleVec3(c, t);
        break;
      case Path::ROTATION:
        sampleQuat(c, t, l.rotation);
        break;
      case Path::SCALE:
        l.scale = sampleVec3(c, t);
        break;
      default:
        break;
    }
  }
  return true;
}

bool Instance::blend(const Animation &anim, float seconds, float weight,
                     bool loop) {
  if (!scene_) return false;
  if (anim.signature && anim.signature != signature_) return false;
  if (!(weight > 0.0f)) return true;  // also NaN
  if (weight > 1.0f) weight = 1.0f;
  const float t = ticksAt(anim, seconds, loop);
  for (int i = 0; i < nodeCount_; i++) marks_[i] = 0;
  for (int i = 0; i < anim.channelCount; i++) {
    const Channel &c = anim.channels[i];
    if (!usable(c, *scene_)) continue;
    NodeTRS &l = locals_[c.node];
    switch (c.path) {
      case Path::TRANSLATION:
        l.translation = mix3(l.translation, sampleVec3(c, t), weight);
        marks_[c.node] |= MARK_T;
        break;
      case Path::ROTATION: {
        float q[4];
        sampleQuat(c, t, q);
        quatMix(l.rotation, q, weight, l.rotation);
        marks_[c.node] |= MARK_R;
        break;
      }
      case Path::SCALE:
        l.scale = mix3(l.scale, sampleVec3(c, t), weight);
        marks_[c.node] |= MARK_S;
        break;
      default:
        break;
    }
  }
  // What the animation does not set is its bind pose
  for (int i = 0; i < nodeCount_; i++) {
    const Node *n = scene_->nodes[i];
    if (!n || !n->trs) continue;
    NodeTRS &l = locals_[i];
    if (!(marks_[i] & MARK_T)) {
      l.translation = mix3(l.translation, n->trs->translation, weight);
    }
    if (!(marks_[i] & MARK_R)) {
      float q[4];
      for (int k = 0; k < 4; k++) q[k] = n->trs->rotation[k];
      quatMix(l.rotation, q, weight, l.rotation);
    }
    if (!(marks_[i] & MARK_S)) l.scale = mix3(l.scale, n->trs->scale, weight);
  }
  return true;
}

NodeTRS *Instance::local(int node) {
  if (!scene_ || node < 0 || node >= nodeCount_) return nullptr;
  const Node *n = scene_->nodes[node];
  return n && n->trs ? &locals_[node] : nullptr;
}

const NodeTRS *Instance::local(int node) const {
  return const_cast<Instance *>(this)->local(node);
}

void Instance::rotate(int node, float angle, const vec3f &axis) {
  NodeTRS *l = local(node);
  if (!l) return;
  const vec3f a = normalize(axis);
  if (a.x == 0.0f && a.y == 0.0f && a.z == 0.0f) return;
  const float s = std::sin(angle * 0.5f), c = std::cos(angle * 0.5f);
  const float q[4] = {a.x * s, a.y * s, a.z * s, c};
  quatMul(l->rotation, q, l->rotation);
  quatNormalize(l->rotation);
}

void Instance::update() {
  if (!scene_) return;
  for (int k = 0; k < orderCount_; k++) {
    const int i = order_[k];
    const Node *n = scene_->nodes[i];
    const mat4f m = n->trs ? compose(locals_[i]) : n->transform;
    worlds_[i] = parents_[i] == NO_PARENT ? m : mulAffine(worlds_[parents_[i]], m);
  }
  mat4f *out = joints_;
  for (int s = 0; s < skinCount_; s++) {
    const Skin &skin = *skins_[s];
    for (int j = 0; j < skin.jointCount; j++, out++) {
      const int node = skin.joints[j];
      const mat4f w = node < nodeCount_ ? worlds_[node] : mat4f::identity();
      *out = skin.inverseBind ? mulAffine(w, skin.inverseBind[j]) : w;
    }
  }
}

mat4f Instance::world(int node) const {
  if (!scene_ || node < 0 || node >= nodeCount_) return mat4f::identity();
  return worlds_[node];
}

const mat4f *Instance::joints(const Skin &skin) const {
  if (!scene_) return nullptr;
  const mat4f *j = joints_;
  for (int s = 0; s < skinCount_; s++) {
    if (skins_[s] == &skin) return j;
    j += skins_[s]->jointCount;
  }
  return nullptr;
}

void Instance::put(Graphics3D &g) const {
  if (!scene_) return;
  for (int k = 0; k < orderCount_; k++) {
    const int i = order_[k];
    const Node *n = scene_->nodes[i];
    if (!n->mesh) continue;
    if (n->skin) {
      g.setSkin(joints(*n->skin), n->skin->jointCount);
      g.putMesh(*n->mesh);
      g.setSkin(nullptr, 0);
    } else {
      if (!g.pushState()) continue;
      g.transform(worlds_[i]);
      g.putMesh(*n->mesh);
      g.popState();
    }
  }
}

}  // namespace shapoco::gfx3d::rig
