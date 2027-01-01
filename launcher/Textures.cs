// Makes sharper copies of a game's textures from the player's own disc files: the game writes its textures out, Real-ESRGAN
// enlarges them 4x, and the results are saved under the same names for the game to pick up (see src/gx_texture.c).
// The border, colour and see-through handling comes from OpenToon.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Threading.Tasks;

class Textures
{
    const int S = 4, Pad = 16; const uint Magic = 0x58544E4F; const string Sharp = "realesrgan-x4plus", Soft = "realesr-animevideov3";
    public const string Made = "4";      // raise it when the results change, so that they are made again
    class Pic { public int W, H; public byte[] P; public int At(int x, int y) { return (y * W + x) * 4; } }   // RGBA

    public static string Dir(string game) { return Path.Combine(game, "textures"); }
    public static bool Ready(string game) { string f = Path.Combine(Dir(game), "made.txt"); return File.Exists(f) && File.ReadAllText(f).Trim() == Made; }

    // Made before rough surfaces got their finer grain (3): that is added in seconds, without the upscaler
    public static bool Old(string game) { string f = Path.Combine(Dir(game), "made.txt"); return File.Exists(f) && File.ReadAllText(f).Trim() == "3"; }

    readonly string game, exe, disc, tool; readonly Action<string, double> say; readonly Action<Process> started;
    public Textures(string game, string exe, string disc, string tool, Action<string, double> say, Action<Process> started) { this.game = game; this.exe = exe; this.disc = disc; this.tool = tool; this.say = say; this.started = started; }

    string Run(string file, string args, Action watch)
    {
        var p = Process.Start(new ProcessStartInfo(file, args) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true, WorkingDirectory = game });
        started(p); string err = ""; p.ErrorDataReceived += (s, e) => { if (e.Data != null && !e.Data.EndsWith("%")) err += e.Data + "\n"; }; p.OutputDataReceived += (s, e) => { }; p.BeginErrorReadLine(); p.BeginOutputReadLine();
        while (!p.WaitForExit(400)) if (watch != null) watch(); p.WaitForExit(); started(null); return p.ExitCode == 0 ? null : (err.Trim() == "" ? "code " + p.ExitCode : err.Trim());
    }

    public void Make()
    {
        string work = Path.Combine(game, "textures.work"), src = Path.Combine(work, "disc"), into = Path.Combine(work, "in"), ready = Path.Combine(game, "textures.new"), dir = Dir(game);
        foreach (var d in new[] { work, ready }) if (Directory.Exists(d)) Directory.Delete(d, true);
        Directory.CreateDirectory(into); Directory.CreateDirectory(ready);
        say("Reading the textures from your disc files", -1);
        string bad = Run(exe, "--disc \"" + disc + "\" --extract-textures \"" + src + "\"", null); if (bad != null) throw new Exception("The game's textures could not be read: " + bad);
        if (Old(game)) { Refine(src, ready, dir); Directory.Delete(work, true); return; }
        var ids = Directory.GetFiles(src, "*.tex").Select(Path.GetFileNameWithoutExtension).ToArray(); int done = 0, pics = 0; var many = new ParallelOptions { MaxDegreeOfParallelism = Math.Max(2, Math.Min(8, Environment.ProcessorCount / 2)) };
        Parallel.ForEach(ids, many, id =>
        {
            var t = Load(Path.Combine(src, id + ".tex")); bool wx = Repeats(t, true), wy = Repeats(t, false), see = SeeThrough(t);
            Save(Bordered(see && !Lettering(t) ? Spread(t) : t, wx, wy), Path.Combine(into, id + ".png")); System.Threading.Interlocked.Increment(ref pics);
            if (see) { Save(Bordered(Mask(t), wx, wy), Path.Combine(into, id + ".a.png")); System.Threading.Interlocked.Increment(ref pics); }
        });
        int step = 0; foreach (var m in new[] { Soft, Sharp })
        {
            string o = Path.Combine(work, m); Directory.CreateDirectory(o); int k = step++;
            bad = Run(Path.Combine(tool, "realesrgan-ncnn-vulkan.exe"), "-i \"" + into + "\" -o \"" + o + "\" -m \"" + Path.Combine(tool, "models") + "\" -n " + m + " -s 4 -t 200 -f png", () => say("Upscaling the textures, part " + (k + 1) + " of 2", (double)Directory.GetFiles(o).Length / pics));
            if (bad != null || Directory.GetFiles(o).Length < pics) throw new Exception("The upscaler did not finish. It needs a graphics card with Vulkan. " + bad);
        }
        Parallel.ForEach(ids, many, id =>
        {
            Finish(id, Load(Path.Combine(src, id + ".tex")), into, Path.Combine(work, Soft), Path.Combine(work, Sharp), Path.Combine(ready, id + ".tex"));
            int n = System.Threading.Interlocked.Increment(ref done); if (n % 20 == 0) say("Saving the textures", (double)n / ids.Length);
        });
        File.WriteAllText(Path.Combine(ready, "made.txt"), Made); if (Directory.Exists(dir)) Directory.Delete(dir, true); Directory.Move(ready, dir); Directory.Delete(work, true);
    }

    void Refine(string src, string ready, string dir)
    {
        var files = Directory.GetFiles(src, "*.tex"); int done = 0;
        Parallel.ForEach(files, new ParallelOptions { MaxDegreeOfParallelism = Math.Max(2, Math.Min(8, Environment.ProcessorCount / 2)) }, f =>
        {
            string name = Path.GetFileName(f), was = Path.Combine(dir, name); if (File.Exists(was)) { Pic t = Load(f), r = Load(was), o = Rough(t, r); if (o != r) Write(o, Path.Combine(ready, name)); }
            int n = System.Threading.Interlocked.Increment(ref done); if (n % 20 == 0) say("Adding detail to walls and floors", (double)n / files.Length);
        });
        foreach (var f in Directory.GetFiles(ready)) { string to = Path.Combine(dir, Path.GetFileName(f)); File.Delete(to); File.Move(f, to); }
        File.WriteAllText(Path.Combine(dir, "made.txt"), Made); Directory.Delete(ready, true);
    }

    static void Finish(string id, Pic t, string into, string soft, string sharp, string file)
    {
        var small = Open(Path.Combine(into, id + ".png")); var a = Open(Path.Combine(soft, id + ".png")); var b = Open(Path.Combine(sharp, id + ".png"));
        // The sharp method draws patterns into faint grain, so where a texture has no clear shapes the soft one is used
        var w = Detail(small); for (int y = 0; y < b.H; y++) for (int x = 0; x < b.W; x++) { double k = Between(w, small.W, small.H, x, y); int i = b.At(x, y); for (int c = 0; c < 3; c++) b.P[i + c] = (byte)(a.P[i + c] + (b.P[i + c] - a.P[i + c]) * k + .5); }
        Restore(b, small);
        var r = new Pic { W = t.W * S, H = t.H * S, P = new byte[t.W * t.H * S * S * 4] }; Pic m = SeeThrough(t) ? Open(Path.Combine(sharp, id + ".a.png")) : null;
        for (int y = 0; y < r.H; y++) for (int x = 0; x < r.W; x++) { int s = b.At(x + Pad * S, y + Pad * S), d = r.At(x, y); r.P[d] = b.P[s]; r.P[d + 1] = b.P[s + 1]; r.P[d + 2] = b.P[s + 2]; int v = m == null ? 255 : m.P[s]; r.P[d + 3] = (byte)(v >= 250 ? 255 : v <= 5 ? 0 : v); }
        if (m != null && Lettering(t)) Outline(r);
        Write(Rough(t, r), file);
    }
    static void Write(Pic r, string file)
    {
        using (var f = new BinaryWriter(new BufferedStream(File.Create(file), 1 << 20)))
        {
            var levels = new List<Pic>(); for (var q = r; ; q = Half(q)) { levels.Add(q); if (q.W <= 4 || q.H <= 4) break; }
            f.Write(Magic); f.Write(r.W); f.Write(r.H); f.Write(levels.Count); foreach (var q in levels) f.Write(q.P);
        }
    }

    // Letters drawn without blending get their dark edge from the hidden black pixels around them. A barely visible black rim keeps that.
    static bool Lettering(Pic t)
    {
        int edge = 0, white = 0, clear = 0, tinted = 0;
        for (int y = 0; y < t.H; y++) for (int x = 0; x < t.W; x++)
        {
            int i = t.At(x, y); if (t.P[i + 3] < 9) { clear++; if (t.P[i] + t.P[i + 1] + t.P[i + 2] > 24) tinted++; continue; }
            if ((x > 0 && t.P[i - 1] < 9) || (x + 1 < t.W && t.P[i + 7] < 9)) { edge++; if (t.P[i + 3] > 249 && Math.Min(t.P[i], Math.Min(t.P[i + 1], t.P[i + 2])) > 200) white++; }
        }
        return edge > 400 && white > edge * .6 && tinted * 100 < clear;
    }
    // As in the original, there is none left of or above a letter: letters start at the edge of their cell, next to another one.
    static void Outline(Pic r)
    {
        int w = r.W, h = r.H; var letter = new int[w * h]; var left = new List<int> { 0 }; var top = new List<int> { 0 }; var todo = new Stack<int>();
        for (int i = 0; i < letter.Length; i++)
        {
            if (letter[i] != 0 || r.P[i * 4 + 3] < 128) continue; int id = left.Count, l = w, t = h; letter[i] = id; todo.Push(i);
            while (todo.Count > 0) { int p = todo.Pop(), x = p % w, y = p / w; l = Math.Min(l, x); t = Math.Min(t, y); for (int v = -1; v < 2; v++) for (int u = -1; u < 2; u++) { int X = x + u, Y = y + v, q = Y * w + X; if (X >= 0 && Y >= 0 && X < w && Y < h && letter[q] == 0 && r.P[q * 4 + 3] >= 128) { letter[q] = id; todo.Push(q); } } }
            left.Add(l); top.Add(t);
        }
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
        {
            int i = r.At(x, y); if (letter[y * w + x] != 0) continue; bool near = false;
            for (int v = -2; v <= 2 && !near; v++) for (int u = -2; u <= 2 && !near; u++) { int X = x + u, Y = y + v; if (u * u + v * v > 4 || X < 0 || Y < 0 || X >= w || Y >= h) continue; int id = letter[Y * w + X]; near = id != 0 && x >= left[id] && y >= top[id]; }
            r.P[i] = r.P[i + 1] = r.P[i + 2] = 0; r.P[i + 3] = (byte)(near ? 8 : 0);
        }
    }

    // Walls, floors and ground are small pictures stretched over a large area, and no upscaler can know what is between their
    // pixels. Rough surfaces look alike at every size, so the finer grain is made from their own: patches of it, picked at random,
    // two, four and eight times smaller, as strong in each place as the original grain is there. Works for textures that repeat.
    static double[] Grain(Pic t, out double[] strength)     // brightness against the surroundings, and how much of that there is around each pixel
    {
        int w = t.W, h = t.H; var l = new double[w * h]; for (int i = 0; i < l.Length; i++) l[i] = (t.P[i * 4] * 3 + t.P[i * 4 + 1] * 6 + t.P[i * 4 + 2]) / 10.0;
        var g = new double[w * h]; var e = new double[w * h];
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { double m = 0; for (int v = -1; v < 2; v++) for (int u = -1; u < 2; u++) m += l[(y + v + h) % h * w + (x + u + w) % w] * (2 - Math.Abs(u)) * (2 - Math.Abs(v)) / 16; g[y * w + x] = (l[y * w + x] - m) / (m + 12); }
        // Outlines and letters are not grain: they stand out from what is usual in the picture, and are left out with what is next to them
        var by = g.Select(q => Math.Abs(q)).OrderBy(q => q).ToArray(); double usual = by[g.Length / 2] + 1e-6, much = 3.2 * usual; var raw = (double[])g.Clone();
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { double top = 0; for (int v = -1; v < 2; v++) for (int u = -1; u < 2; u++) top = Math.Max(top, Math.Abs(raw[(y + v + h) % h * w + (x + u + w) % w]) * (u == 0 && v == 0 ? 1 : .8)); if (top > much) g[y * w + x] *= Math.Max(0, 1 - (top - much) / much); }
        double share = by[g.Length / 4] < .2 * usual ? 0 : Math.Max(0, Math.Min(1, (4.6 - by[g.Length * 9 / 10] / usual) / 1.4)) * Math.Max(0, Math.Min(1, (.075 - usual) / .012));       // much contrast everywhere: a drawing
        for (int i = 0; i < g.Length; i++) g[i] *= share;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { double m = 0; for (int v = -3; v < 4; v++) for (int u = -3; u < 4; u++) { double q = g[(y + v + h) % h * w + (x + u + w) % w]; m += q * q; } e[y * w + x] = Math.Sqrt(m / 49); }
        strength = e; return g;
    }
    static double Wrapped(double[] p, int w, int h, double x, double y)
    {
        int X = (int)Math.Floor(x), Y = (int)Math.Floor(y); double u = x - X, v = y - Y; X = ((X % w) + w) % w; Y = ((Y % h) + h) % h; int a = (X + 1) % w, b = (Y + 1) % h;
        return (p[Y * w + X] * (1 - u) + p[Y * w + a] * u) * (1 - v) + (p[b * w + X] * (1 - u) + p[b * w + a] * u) * v;
    }
    static Pic Rough(Pic t, Pic r)
    {
        int w = t.W, h = t.H; if (w < 32 || h < 32 || w * h > 65536 || SeeThrough(t) || !(Repeats(t, true) || Repeats(t, false))) return r;
        int black = 0; for (int i = 0; i < t.P.Length; i += 4) if (t.P[i] + t.P[i + 1] + t.P[i + 2] < 40) black++; if (black > w * h / 20) return r;      // a glow, a reflection, an eye
        double[] e, g = Grain(t, out e); var sorted = e.OrderBy(x => x).ToArray(); double mean = e.Average(); if (mean < .0025 || sorted[sorted.Length / 5] < mean * .4) return r;      // grain only in places: a picture of something
        int k = w * h > 16384 ? S : S * 2, W = w * k, H = h * k; var o = new Pic { W = W, H = H, P = new byte[W * H * 4] };
        var add = new double[W * H]; double[] size = { 1.5, 1.4, 1.2 };
        for (int oct = 0, m = k / 2; m >= 1; oct++, m /= 2)
        {
            int nx = Math.Max(2, (int)Math.Round(W / (20.0 * m))), ny = Math.Max(2, (int)Math.Round(H / (20.0 * m))); var rnd = new Random(oct * 7 + w); var ox = new double[nx * ny]; var oy = new double[nx * ny]; for (int i = 0; i < ox.Length; i++) { ox[i] = rnd.Next(w); oy[i] = rnd.Next(h); }
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
            {
                double cx = (double)x * nx / W, cy = (double)y * ny / H; int i = (int)cx, j = (int)cy; cx -= i; cy -= j; cx = cx * cx * (3 - 2 * cx); cy = cy * cy * (3 - 2 * cy); double s = 0, n = 0;
                for (int c = 0; c < 4; c++) { double a = ((c & 1) == 1 ? cx : 1 - cx) * (c > 1 ? cy : 1 - cy); if (a < .001) continue; int q = (j + c / 2) % ny * nx + (i + (c & 1)) % nx; s += a * Wrapped(g, w, h, (double)x / m + ox[q], (double)y / m + oy[q]); n += a * a; }
                add[y * W + x] += s / Math.Sqrt(n) * size[oct];
            }
        }
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
        {
            double sx = (x + .5) / k - .5, sy = (y + .5) / k - .5, f = 1 + Math.Max(-.22, Math.Min(.22, add[y * W + x])) * Math.Min(1.6, Wrapped(e, w, h, sx, sy) / mean); int d = o.At(x, y); o.P[d + 3] = 255;
            double rx = (x + .5) * r.W / W - .5, ry = (y + .5) * r.H / H - .5; int X = (int)Math.Floor(rx), Y = (int)Math.Floor(ry); double u = rx - X, v = ry - Y; X = (X + r.W) % r.W; Y = (Y + r.H) % r.H; int X1 = (X + 1) % r.W, Y1 = (Y + 1) % r.H;
            for (int c = 0; c < 3; c++) { double p = (r.P[r.At(X, Y) + c] * (1 - u) + r.P[r.At(X1, Y) + c] * u) * (1 - v) + (r.P[r.At(X, Y1) + c] * (1 - u) + r.P[r.At(X1, Y1) + c] * u) * v; o.P[d + c] = (byte)Math.Max(0, Math.Min(255, p * f + .5)); }
        }
        return o;
    }

    // How clear the shapes are around each pixel, 0 to 1
    static float[] Detail(Pic p)
    {
        int w = p.W, h = p.H; var e = new float[w * h]; Func<int, int, int> l = (x, y) => { int i = p.At(Clamp(x, w), Clamp(y, h)); return p.P[i] * 3 + p.P[i + 1] * 6 + p.P[i + 2]; };
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int lo = 9999, hi = 0; for (int v = -1; v < 2; v++) for (int u = -1; u < 2; u++) { int q = l(x + u, y + v); if (q < lo) lo = q; if (q > hi) hi = q; } e[y * w + x] = (hi - lo) / 10f; }
        var o = new float[w * h]; for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { float s = 0; for (int v = -2; v < 3; v++) for (int u = -2; u < 3; u++) s += e[Clamp(y + v, h) * w + Clamp(x + u, w)]; s = Math.Max(0, Math.Min(1, (s / 25 - 14) / 14)); o[y * w + x] = s * s * (3 - 2 * s); }
        return o;
    }
    static double Between(float[] v, int w, int h, int x, int y)
    {
        double fx = (x + .5) / S - .5, fy = (y + .5) / S - .5; int X = (int)Math.Floor(fx), Y = (int)Math.Floor(fy); fx -= X; fy -= Y;
        return (v[Clamp(Y, h) * w + Clamp(X, w)] * (1 - fx) + v[Clamp(Y, h) * w + Clamp(X + 1, w)] * fx) * (1 - fy) + (v[Clamp(Y + 1, h) * w + Clamp(X, w)] * (1 - fx) + v[Clamp(Y + 1, h) * w + Clamp(X + 1, w)] * fx) * fy;
    }
    static int Clamp(int v, int e) { return v < 0 ? 0 : v >= e ? e - 1 : v; }

    // What the enlarged picture lacks against the original (fine grain, small colour shifts) goes back in, except along strong edges
    static void Restore(Pic big, Pic small)
    {
        int w = small.W, h = small.H; var low = new float[w * h * 3]; var lack = new float[w * h * 3];
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int c = 0; c < 3; c++) { int s = 0; for (int v = 0; v < S; v++) for (int u = 0; u < S; u++) s += big.P[big.At(x * S + u, y * S + v) + c]; low[(y * w + x) * 3 + c] = s / (float)(S * S); }
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
        {
            float edge = 0; for (int c = 0; c < 3; c++) edge = Math.Max(edge, Math.Abs(low[(y * w + Clamp(x + 1, w)) * 3 + c] - low[(y * w + Clamp(x - 1, w)) * 3 + c]) + Math.Abs(low[(Clamp(y + 1, h) * w + x) * 3 + c] - low[(Clamp(y - 1, h) * w + x) * 3 + c]));
            float share = 1 - Math.Min(1, Math.Max(0, (edge - 30) / 50)); for (int c = 0; c < 3; c++) { int i = (y * w + x) * 3 + c; lack[i] = (small.P[(y * w + x) * 4 + c] - low[i]) * share; }
        }
        var cubic = new float[S][]; for (int i = 0; i < S; i++) { double t = ((i + .5) / S + .5) % 1, a = -.5; cubic[i] = new[] { (float)(a * t * t * t - 2 * a * t * t + a * t), (float)((a + 2) * t * t * t - (a + 3) * t * t + 1), (float)(-(a + 2) * t * t * t + (2 * a + 3) * t * t - a * t), (float)(a * t * t - a * t * t * t) }; }
        for (int y = 0; y < big.H; y++) for (int x = 0; x < big.W; x++)
        {
            int X = (int)Math.Floor((x + .5) / S - .5), Y = (int)Math.Floor((y + .5) / S - .5), o = big.At(x, y); var wx = cubic[x % S]; var wy = cubic[y % S];
            for (int c = 0; c < 3; c++) { float s = 0; for (int v = 0; v < 4; v++) for (int u = 0; u < 4; u++) s += lack[(Clamp(Y + v - 1, h) * w + Clamp(X + u - 1, w)) * 3 + c] * wx[u] * wy[v]; big.P[o + c] = (byte)Math.Min(255, Math.Max(0, big.P[o + c] + s + .5f)); }
        }
    }

    static bool SeeThrough(Pic t) { for (int i = 3; i < t.P.Length; i += 4) if (t.P[i] < 255) return true; return false; }
    static Pic Mask(Pic t) { var o = new byte[t.P.Length]; for (int i = 0; i < o.Length; i += 4) { o[i] = o[i + 1] = o[i + 2] = t.P[i + 3]; o[i + 3] = 255; } return new Pic { W = t.W, H = t.H, P = o }; }
    static Pic Half(Pic p)
    {
        var o = new Pic { W = Math.Max(1, p.W / 2), H = Math.Max(1, p.H / 2) }; o.P = new byte[o.W * o.H * 4];
        for (int y = 0; y < o.H; y++) for (int x = 0; x < o.W; x++) { int i = p.At(x * 2, y * 2), r = x * 2 + 1 < p.W ? 4 : 0, d = y * 2 + 1 < p.H ? p.W * 4 : 0, q = o.At(x, y); for (int c = 0; c < 4; c++) o.P[q + c] = (byte)((p.P[i + c] + p.P[i + r + c] + p.P[i + d + c] + p.P[i + r + d + c] + 2) / 4); }
        return o;
    }
    // Hidden colours would bleed into the edges: spread the visible ones over them
    static Pic Spread(Pic t)
    {
        int w = t.W, h = t.H, left = 0; var o = (byte[])t.P.Clone(); var known = new bool[w * h]; for (int i = 0; i < known.Length; i++) { known[i] = t.P[i * 4 + 3] > 8; if (!known[i]) left++; }
        for (int round = 0; left > 0 && left < w * h && round < 64; round++)
        {
            var add = new List<int>();
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
            {
                int i = y * w + x, r = 0, g = 0, b = 0, n = 0; if (known[i]) continue;
                for (int v = -1; v < 2; v++) for (int u = -1; u < 2; u++) { int X = x + u, Y = y + v; if (X < 0 || Y < 0 || X >= w || Y >= h || !known[Y * w + X]) continue; int j = (Y * w + X) * 4; r += o[j]; g += o[j + 1]; b += o[j + 2]; n++; }
                if (n > 0) { add.Add(i); add.Add(r / n); add.Add(g / n); add.Add(b / n); }
            }
            if (add.Count == 0) break; for (int k = 0; k < add.Count; k += 4) { int i = add[k]; o[i * 4] = (byte)add[k + 1]; o[i * 4 + 1] = (byte)add[k + 2]; o[i * 4 + 2] = (byte)add[k + 3]; known[i] = true; left--; }
        }
        return new Pic { W = w, H = h, P = o };
    }
    // A texture that continues over its own edge gets that continuation as a border, others their edge pixels
    static bool Repeats(Pic t, bool across)
    {
        int n = across ? t.H : t.W, len = across ? t.W : t.H; if (len < 8) return false; double seam = 0, inside = 0; Func<int, int, int, int> px = (i, k, c) => t.P[(across ? t.At(k, i) : t.At(i, k)) + c];
        for (int i = 0; i < n; i++) for (int c = 0; c < 4; c++) { seam += Math.Abs(px(i, 0, c) - px(i, len - 1, c)); foreach (int k in new[] { 0, len / 4, len / 2, len - 2 }) inside += Math.Abs(px(i, k, c) - px(i, k + 1, c)) / 4.0; }
        return seam <= inside * 1.6 + n * 2;
    }
    static Pic Bordered(Pic t, bool wx, bool wy)
    {
        var o = new Pic { W = t.W + Pad * 2, H = t.H + Pad * 2 }; o.P = new byte[o.W * o.H * 4]; Func<int, int, bool, int> pick = (v, n, wrap) => wrap ? ((v % n) + n) % n : Clamp(v, n);
        for (int y = 0; y < o.H; y++) for (int x = 0; x < o.W; x++) Buffer.BlockCopy(t.P, t.At(pick(x - Pad, t.W, wx), pick(y - Pad, t.H, wy)), o.P, o.At(x, y), 4);
        return o;
    }

    static Pic Load(string f) { using (var r = new BinaryReader(File.OpenRead(f))) { if (r.ReadUInt32() != Magic) throw new Exception(f + " is not a texture."); var p = new Pic { W = r.ReadInt32(), H = r.ReadInt32() }; r.ReadInt32(); p.P = r.ReadBytes(p.W * p.H * 4); return p; } }
    static void Save(Pic p, string f)
    {
        using (var b = new Bitmap(p.W, p.H, PixelFormat.Format24bppRgb))
        {
            var d = b.LockBits(new Rectangle(0, 0, p.W, p.H), ImageLockMode.WriteOnly, PixelFormat.Format24bppRgb); var row = new byte[p.W * 3];
            for (int y = 0; y < p.H; y++) { for (int x = 0; x < p.W; x++) { int i = p.At(x, y); row[x * 3] = p.P[i + 2]; row[x * 3 + 1] = p.P[i + 1]; row[x * 3 + 2] = p.P[i]; } System.Runtime.InteropServices.Marshal.Copy(row, 0, d.Scan0 + y * d.Stride, row.Length); }
            b.UnlockBits(d); b.Save(f, ImageFormat.Png);
        }
    }
    static Pic Open(string f)
    {
        using (var b = new Bitmap(f))
        {
            var p = new Pic { W = b.Width, H = b.Height }; p.P = new byte[p.W * p.H * 4]; var d = b.LockBits(new Rectangle(0, 0, p.W, p.H), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb); var row = new byte[p.W * 4];
            for (int y = 0; y < p.H; y++) { System.Runtime.InteropServices.Marshal.Copy(d.Scan0 + y * d.Stride, row, 0, row.Length); for (int x = 0; x < p.W; x++) { int i = p.At(x, y); p.P[i] = row[x * 4 + 2]; p.P[i + 1] = row[x * 4 + 1]; p.P[i + 2] = row[x * 4]; p.P[i + 3] = 255; } }
            b.UnlockBits(d); return p;
        }
    }
}
