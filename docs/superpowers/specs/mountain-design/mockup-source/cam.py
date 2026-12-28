"""The engine's camera: world point to pixel. Same formula as the approved mockups (geo.py), with the view angle free."""
import math
class Cam:
    def __init__(s, x, y, z, yaw, pitch, w, h, fov=38.0):
        a, b = math.radians(yaw), math.radians(pitch); s.e = (x, y, z); s.w, s.h = w, h; s.k = h / 2 / math.tan(math.radians(fov) / 2)
        s.f = (-math.sin(a) * math.cos(b), math.sin(b), -math.cos(a) * math.cos(b)); s.r = (math.cos(a), 0.0, -math.sin(a))
        f, r = s.f, s.r; s.u = (r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0])
    def px(s, p):
        d = [p[i] - s.e[i] for i in range(3)]; t = lambda a: sum(d[i] * a[i] for i in range(3)); z = t(s.f); return s.w / 2 + s.k * t(s.r) / z, s.h / 2 - s.k * t(s.u) / z, z
def place(p, at, yaw):                                         # a point of the person into the level
    a = math.radians(yaw); c, s = math.cos(a), math.sin(a); return (at[0] + c * p[0] + s * p[2], at[1] + p[1], at[2] - s * p[0] + c * p[2])
