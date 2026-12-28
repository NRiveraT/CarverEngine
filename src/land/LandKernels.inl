// Included by LandKernelsPlain.cpp and LandKernelsAvx2.cpp, after each has defined F (eight floats) and its operations.
//
// Share and Cut are ported from the compute shader erosion.glsl of github.com/H-Schott/MultiScaleErosion: Schott, Galin, Guerin,
// Paris, Peytavie 2024, "Terrain Amplification using Multi-scale Erosion", MIT, copyright 2023 Schott, see THIRD_PARTY_NOTICES.md.

static const float kLength[8] = {1, 1.41421356f, 1, 1.41421356f, 1, 1.41421356f, 1, 1.41421356f};

static F PowF(F x, float p)  // x^p for x > 0, relative error about 1e-4
{
  F e, m;
  Split(x, e, m);
  const F s = Div(Sub(m, K(1.41421356f)), Add(m, K(1.41421356f))), s2 = Mul(s, s);
  const F l = Add(Add(e, K(.5f)), Mul(s, Add(K(2.88539008f), Mul(s2, Add(K(.96179669f), Mul(s2, K(.59897f)))))));
  const F y = Max(Mul(l, K(p)), K(-126)), f = Floor(y), r = Sub(y, f);
  const F q = Add(K(1), Mul(r, Add(K(.69314718f), Mul(r, Add(K(.24022651f), Mul(r, Add(K(.05550411f), Mul(r, Add(K(.00961813f), Mul(r, K(.00133336f)))))))))));
  return Scale(q, f);
}

static void Share(const KernelGrid& g, const float* height, const float* water, float* const flux[8], ptrdiff_t row)
{
  for (ptrdiff_t o = row; o < row + g.n; o += 8) {
    const F z = Load(height + o);
    F w[8], sum = K(0);
    for (int k = 0; k < 8; ++k) {
      const F d = Mul(Sub(z, Load(height + o + g.off[k])), K(g.inv[k]));
      w[k] = And(PowF(Max(d, K(1e-7f)), 1.3f), Above(d, K(1e-7f)));
      sum = Add(sum, w[k]);
    }
    const F each = Mul(Load(water + o), Div(K(1), Max(sum, K(1e-12f))));
    for (int k = 0; k < 8; ++k) Store(flux[k] + o, Mul(w[k], each));
  }
}

static void Cut(const KernelGrid& g, const float* height, float* next, float* water, const float* const flux[8], const float* soft,
                const float* open, float strength, ptrdiff_t row)
{
  for (ptrdiff_t o = row; o < row + g.n; o += 8) {
    F w = K(g.cell * 1.41421356f);
    for (int k = 0; k < 8; ++k) w = Add(w, Load(flux[k] + o - g.off[k]));
    const F z = Load(height + o);
    F slope = K(0), low = z;
    for (int k = 0; k < 8; ++k) {
      const F q = Load(height + o + g.off[k]);
      const F d = Mul(Sub(z, q), K(g.inv[k])), lower = Above(d, slope);
      slope = Pick(slope, d, lower);
      low = Pick(low, q, lower);
    }
    const F power = Mul(Mul(PowF(w, .8f), Min(Mul(slope, slope), K(1))), Mul(K(strength), Load(soft + o)));
    const F v = Max(Sub(z, Min(power, K(10000 * strength))), low);
    Store(next + o, Pick(z, v, Above(Load(open + o), K(.5f))));
    Store(water + o, w);
  }
}
