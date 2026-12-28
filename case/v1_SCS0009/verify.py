"""Run from this folder after installing numpy and manifold3d. Re-export all meshes after editing CAD."""
from pathlib import Path
import numpy as np, manifold3d as m

def load(f):
    a = np.fromfile(Path('print' if f in ('front', 'rear', 'yoke', 'pin', 'feet_SCS0009') else 'reference') / (f + '.stl'), dtype='3f4,(3,3)f4,u2', offset=84)['f1'].reshape(-1, 3)
    v, i = np.unique(a, axis=0, return_inverse=True)
    obj = m.Manifold(m.Mesh(v, i.reshape(-1, 3).astype('uint32')))
    assert obj.status() == m.Error.NoError and len(obj.decompose()) == 1 and (obj.volume() > 0), f
    print(f, obj.status(), round(obj.volume(), 2), len(obj.decompose()))
    return obj
Z = 44.57021419446
f, r = [load(k).translate((0.7268175492, 4.7268175492, 16.46264277207 - Z)) for k in ['front', 'rear']]
s = load('shell').translate((0, -17, -4.500635))
y = load('yoke')
feet = load('feet_SCS0009').translate((0, 0, -Z))
import itertools

def pan(p, z):
    return p.rotate((0, 90, 0)).translate((0, 0, z - Z))
motor, arm, screw, pin = map(load, ['motor', 'arm', 'screw', 'pin'])
fixed = dict(feet=feet, pa=pan(load('panarm'), 23.97021419446), ps=pan(load('panscrew'), 23.52021419446))
body = dict(front=f, rear=r, tilt=motor, pan=pan(motor, Z - 18.65))
head = dict(shell=s, yoke=y, pin=pin, arm=arm, screw=screw)

def compare(u, v):
    for (i, a), (j, b) in itertools.product(u.items(), v.items()):
        aa, bb = a.bounding_box(), b.bounding_box()
        if any(aa[k+3] <= bb[k] or bb[k+3] <= aa[k] for k in range(3)):
            continue
        if (a ^ b).volume() > 0.0001:
            raise ValueError((i, j, (a ^ b).volume()))

# Both axes share one horn geometry. The Pan reference has a local origin offset.
assert abs(arm.volume() - fixed['pa'].volume()) < 0.001
assert (arm ^ load('panarm').translate((1.95,0,0))).volume() > arm.volume()-0.01  # Independent STL tessellations differ by 0.0072 cubic mm.

def scan():
    for (i, a), (j, b) in itertools.combinations((fixed | body | head).items(), 2):
        compare({i: a}, {j: b})
    low = 100
    for t in range(-30, 11):
        group = {k: v.rotate((t, 0, 0)) for k, v in head.items()}
        compare(group, body)
        low = min(low, min((v.bounding_box()[2] for v in group.values())))
    assert low > feet.bounding_box()[5]
    print('lowest head', low + Z, 'highest fixed', max((a.bounding_box()[5] for a in fixed.values())) + Z, flush=True)
    for p in range(-100, 101, 2):
        compare({k: v.rotate((0, 0, p)) for k, v in body.items()}, fixed)
    print('pan done', flush=True)
    for d in range(51):
        compare({'shell': s.translate((0, -d, 0))}, body | {k: v for k, v in head.items() if k != 'shell'})
    print('slide done')
    for d in range(21):
        compare({'pin': pin.translate((-d, 0, 0))}, body | {'yoke': y})
    print('pin done')
scan()
rot = [{k: v.rotate((0, 0, -p)) for k, v in fixed.items() if k != 'feet'} for p in range(-100, 101, 2)]
for t in range(-30, 11):
    group = {k: v.rotate((t, 0, 0)) for k, v in head.items()}
    for fix in rot:
        compare({k: v for k, v in group.items() if v.bounding_box()[2] + Z < max((q.bounding_box()[5] for q in fixed.values())) + Z}, fix)
print('4141 combined')
for i in range(1, 31):
    compare({'front': f.translate((0, -i, 0)), 'rear': r.translate((0, i, 0))}, {k: v for k, v in (body | head).items() if k not in ['front', 'rear', 'shell', 'pin']})
for i in range(36):
    compare({'motor': motor.translate((-2, -i, 0))}, {'y': y, 'a': arm})
for i in range(21):
    compare({'motor': motor.translate((-i / 10, 0, 0))}, {'y': y, 'a': arm})
tool = m.Manifold.cylinder(40, 2.3).rotate((0, 90, 0)).translate((21.1, 0, 0))
compare({'tool': tool}, body | {'y': y})
compare({'tool': m.Manifold.cylinder(20, 2.3).translate((0, 0, 5.07 - Z - 20))}, {'feet': feet})
print('Insertion and driver checks passed')

# The seated pin must clear the wall, then meet it before leaving the socket.
gap = min(h.distance * 10 for h in s.ray_cast((-19, 0, 0), (-29, 0, 0))) + pin.bounding_box()[0] + 19
engagement = pin.bounding_box()[3] - f.bounding_box()[0]
assert 0 < gap < engagement
compare({'pin': pin.translate((-gap + 0.01, 0, 0))}, {'shell': s, 'yoke': y, 'front': f})
assert (pin.translate((-gap - 0.01, 0, 0)) ^ s).volume() > 0.0001
print('Shell stop gap and remaining engagement (mm)', gap, engagement - gap)
