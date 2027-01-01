// OpenNeutron launcher: pick a game, supply your own disc image, build it, set options, play.
// Games come from games.txt, so adding one needs no code. The only thing it downloads is the
// upscaler for sharper textures and movies, after asking.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Effects;
using System.Windows.Media.Imaging;
using System.Windows.Shapes;
using Path = System.IO.Path;

class Game { public string Id, Title, Year, Exe, Note; public Border Card; public TextBlock State; public Ellipse Dot; public Border Banner; public BitmapSource Back, Logo; }

// Reads the artwork from the extracted disc, so none has to be shipped with the launcher
static class Art
{
    static BitmapSource Make(int w, int h, byte[] bgra) { var b = BitmapSource.Create(w, h, 96, 96, PixelFormats.Bgra32, null, bgra, w * 4); b.Freeze(); return b; }
    // Boy Genius full-screen pictures: 640x512, 24-bit, one per PIX archive. Black becomes transparent for logos.
    static BitmapSource Pix(string file, bool logo)
    {
        var b = File.ReadAllBytes(file); byte[] key = { 0, 0, 2, 0x80, 0, 0, 2, 0 }; int o = 0;
        for (int i = 0x800; i < 0x900 && o == 0; i++) { int k = 0; while (k < 8 && b[i + k] == key[k]) k++; if (k == 8) o = i + 18; }
        if (o == 0 || o + 640 * 512 * 3 > b.Length) return null;
        var p = new byte[640 * 512 * 4];
        for (int i = 0; i < 640 * 512; i++)
        {
            int B = b[o + i * 3], G = b[o + i * 3 + 1], R = b[o + i * 3 + 2], a = 255;
            if (logo) { a = Math.Min(255, Math.Max(R, Math.Max(G, B)) * 3); if (a > 0) { B = Math.Min(255, B * 255 / a); G = Math.Min(255, G * 255 / a); R = Math.Min(255, R * 255 / a); } }
            p[i * 4] = (byte)B; p[i * 4 + 1] = (byte)G; p[i * 4 + 2] = (byte)R; p[i * 4 + 3] = (byte)a;
        }
        return Make(640, 512, p);
    }
    static uint BE(byte[] b, int o) { return (uint)(b[o] << 24 | b[o + 1] << 16 | b[o + 2] << 8 | b[o + 3]); }
    static int Chan(int v, uint m) { if (m == 0) return 255; int s = 0; while ((m >> s & 1) == 0) s++; return (int)(((uint)v & m) >> s) * 255 / (int)(m >> s); }
    // Attack of the Twonkies: a .pak archive holding pictures split into four 256x256 16-bit tiles
    static BitmapSource Pak(string file, string name)
    {
        var p = new byte[512 * 512 * 4]; int found = 0;
        using (var f = File.OpenRead(file))
        {
            var h = new byte[24]; f.Read(h, 0, 24); int names = (int)BE(h, 16), n = (int)BE(h, 20), nl = (int)BE(h, 8); var d = new byte[n * 12]; f.Read(d, 0, d.Length); var t = new byte[nl]; f.Position = names; f.Read(t, 0, nl);
            for (int i = 0; i < n; i++)
            {
                int s = (int)BE(d, i * 12), e = s; while (e < nl && t[e] != 0) e++; string nm = Encoding.ASCII.GetString(t, s, e - s); if (nm.Length != name.Length + 1 || !nm.StartsWith(name)) continue;
                int q = nm[nm.Length - 1] - '1', sz = (int)BE(d, i * 12 + 8); if (q < 0 || q > 3 || sz < 128 + 131072) continue; var b = new byte[sz]; f.Position = BE(d, i * 12 + 4); f.Read(b, 0, sz); found++;
                uint mr = BitConverter.ToUInt32(b, 92), mg = BitConverter.ToUInt32(b, 96), mb = BitConverter.ToUInt32(b, 100), ma = BitConverter.ToUInt32(b, 104);
                for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) { int v = b[128 + (y * 256 + x) * 2] << 8 | b[129 + (y * 256 + x) * 2], o = (((q >> 1) * 256 + y) * 512 + (q & 1) * 256 + x) * 4; p[o] = (byte)Chan(v, mb); p[o + 1] = (byte)Chan(v, mg); p[o + 2] = (byte)Chan(v, mr); p[o + 3] = (byte)Chan(v, ma); }
            }
        }
        // Some pictures use only part of the opacity range: stretch it so the most solid point is fully solid
        int top = 1; for (int i = 3; i < p.Length; i += 4) top = Math.Max(top, p[i]); for (int i = 3; i < p.Length; i += 4) p[i] = (byte)(p[i] * 255 / top);
        return found == 4 ? Make(512, 512, p) : null;
    }
    static BitmapSource Soften(BitmapSource b)
    {
        var small = new TransformedBitmap(b, new ScaleTransform(8.0 / b.PixelWidth, 6.0 / b.PixelHeight)); var px = new byte[8 * 6 * 4]; new FormatConvertedBitmap(small, PixelFormats.Bgra32, null, 0).CopyPixels(px, 32, 0);
        int w = 320, h = 240; var o = new byte[w * h * 4];
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
        {
            double u = x * 7.0 / (w - 1), v = y * 5.0 / (h - 1); int x0 = Math.Min(6, (int)u), y0 = Math.Min(4, (int)v); double a = u - x0, c = v - y0; a = a * a * (3 - 2 * a); c = c * c * (3 - 2 * c);
            for (int k = 0; k < 3; k++) { double t = (px[(y0 * 8 + x0) * 4 + k] * (1 - a) + px[(y0 * 8 + x0 + 1) * 4 + k] * a) * (1 - c) + (px[(y0 * 8 + 8 + x0) * 4 + k] * (1 - a) + px[(y0 * 8 + 9 + x0) * 4 + k] * a) * c; o[(y * w + x) * 4 + k] = (byte)(t * .75); }
            o[(y * w + x) * 4 + 3] = 255;
        }
        return Make(w, h, o);
    }
    public static void Load(Game g, string dir)
    {
        g.Back = g.Logo = null; string f = Path.Combine(dir, "files");
        try
        {
            if (g.Id == "GJNE78") { g.Back = Pix(Path.Combine(f, "LEVEL3", "PIX", "LEVEL39.DGC"), false); g.Logo = new CroppedBitmap(Pix(Path.Combine(f, "LEVEL0", "pix", "LEVEL00.DGC"), true), new Int32Rect(90, 76, 450, 290)); }
            if (g.Id == "GJYE78") { g.Back = Soften(new CroppedBitmap(Pak(Path.Combine(f, "Data", "PlayBoss.pak"), "tex_ui_playboss_loading"), new Int32Rect(75, 110, 365, 300))); g.Logo = new CroppedBitmap(Pak(Path.Combine(f, "Data", "Menu.pak"), "tx8_ui_frontend_aott"), new Int32Rect(0, 125, 512, 310)); }
        }
        catch (Exception x) { Console.WriteLine("artwork: " + x.Message); }
    }
}

class Launcher : Window
{
    static readonly string Root = AppDomain.CurrentDomain.BaseDirectory;
    // The engine's source is next to the launcher; discs, built games and saves are in the user's folder and survive updates
    static readonly string Home = Environment.GetEnvironmentVariable("OPENNEUTRON_HOME") ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "OpenNeutron");
    static readonly string Ini = Path.Combine(Home, "launcher.ini");
    static readonly string Version = File.Exists(Path.Combine(Root, "version.txt")) ? File.ReadAllText(Path.Combine(Root, "version.txt")).Trim() : "development";
    readonly Dictionary<string, string> cfg = new Dictionary<string, string>();
    readonly List<Game> games = new List<Game>();
    Game cur; bool busy; Process running;
    readonly StackPanel list = new StackPanel(); readonly Grid page = new Grid();
    TextBlock status; Button play, disc, again; ProgressBar bar; bool settings;

    static Brush B(string c) { var b = (Brush)new BrushConverter().ConvertFromString(c); b.Freeze(); return b; }
    static readonly Brush Text1 = B("#FFFFFF"), Text2 = B("#B4B4C0"), Panel = B("#3A3A4A"), Card = B("#23232F"), Side = B("#0E0E13"), Accent = B("#EE6C1A"), Line = B("#4A4A5C"), Good = B("#7AC52E"), Off = B("#9A9AA8");

    [STAThread] static int Main(string[] a)
    {
        var l = new Launcher();
        if (a.Length == 1 && a[0] == "--check") { File.WriteAllText(Path.Combine(Home, "check.txt"), l.Report()); return 0; }
        if (a.Length == 3 && a[0] == "--import") { var g = l.games.First(x => x.Id == a[1]); string e = Extract(a[2], g); File.WriteAllText(Path.Combine(Home, "import.txt"), e ?? "ok"); return e == null ? 0 : 1; }
        if (a.Length == 2 && a[0] == "--upscale") { var g = l.games.First(x => x.Id == a[1]); string e = MakeSharper(g, false, (t, v) => { }, p => { }); File.WriteAllText(Path.Combine(Home, "upscale.txt"), e ?? "ok"); return e == null ? 0 : 1; }
        if (a.Length == 2 && a[0] == "--icon") { var c = new Border { Width = 256, Height = 256, CornerRadius = new CornerRadius(48), Background = Side, Child = new Viewbox { Child = Atom(), Margin = new Thickness(22) } }; c.Measure(new Size(256, 256)); c.Arrange(new Rect(0, 0, 256, 256)); c.UpdateLayout(); var r = new RenderTargetBitmap(256, 256, 96, 96, PixelFormats.Pbgra32); r.Render(c); var en = new PngBitmapEncoder(); en.Frames.Add(BitmapFrame.Create(r)); using (var f = File.Create(a[1])) en.Save(f); return 0; }
        if (a.Length >= 2 && a[0] == "--picture")   // draw the window to a PNG without showing it (for checking the layout)
        {
            if (a.Length > 2) { if (a[2] == "settings") { l.cur = l.games[0]; l.settings = true; } l.Select(l.settings ? l.games[0] : l.games[int.Parse(a[2])]); } var c = (FrameworkElement)l.Content; l.Content = null; var bd = new Border { Child = c, Background = l.Background, Width = 1180, Height = 715 }; System.Windows.Documents.TextElement.SetFontFamily(bd, l.FontFamily); System.Windows.Documents.TextElement.SetForeground(bd, Text1);
            bd.Measure(new Size(1180, 715)); bd.Arrange(new Rect(0, 0, 1180, 715)); bd.UpdateLayout();
            var r = new System.Windows.Media.Imaging.RenderTargetBitmap(1180, 715, 96, 96, PixelFormats.Pbgra32); r.Render(bd);
            var en = new System.Windows.Media.Imaging.PngBitmapEncoder(); en.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(r)); using (var f = File.Create(a[1])) en.Save(f); return 0;
        }
        new Application().Run(l); return 0;
    }

    string Report()
    {
        return string.Join("\n", games.Select(g => string.Format("{0} {1}: program {2}, disc {3}, arguments {4}", g.Id, g.Title, HasExe(g) ? "built" : "not built", HasDisc(g) ? "ready" : "not added", Args(g))));
    }

    Launcher()
    {
        if (File.Exists(Ini)) foreach (var l in File.ReadAllLines(Ini)) { int i = l.IndexOf('='); if (i > 0) cfg[l.Substring(0, i)] = l.Substring(i + 1); }
        // Up to 0.2 the sharpness numbers were one lower for 1080p, 1440p and 4K
        if (cfg.Count > 0 && !cfg.ContainsKey("sharpness")) foreach (var k in cfg.Keys.Where(x => x.EndsWith(".scale")).ToList()) { string v = cfg[k]; if (v == "2" || v == "3" || v == "4") cfg[k] = (int.Parse(v) + 1).ToString(); } cfg["sharpness"] = "2";
        foreach (var l in File.ReadAllLines(Path.Combine(Root, "launcher", "games.txt")))
        {
            if (l.StartsWith("#") || l.Trim() == "") continue; var p = l.Split('|').Select(x => x.Trim()).ToArray(); if (p.Length < 5) continue;
            games.Add(new Game { Id = p[0], Title = p[1], Year = p[2], Exe = p[3], Note = p[4] });
        }
        Title = "OpenNeutron"; try { Icon = System.Windows.Interop.Imaging.CreateBitmapSourceFromHIcon(System.Drawing.Icon.ExtractAssociatedIcon(System.Reflection.Assembly.GetExecutingAssembly().Location).Handle, Int32Rect.Empty, null); } catch { } Width = 1190; Height = 745; MinWidth = 900; MinHeight = 600; WindowStartupLocation = WindowStartupLocation.CenterScreen;
        FontFamily = new FontFamily("Segoe UI"); Foreground = Text1; UseLayoutRounding = true; Background = Side; Restore();
        var grid = new Grid(); grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(300) }); grid.ColumnDefinitions.Add(new ColumnDefinition());
        var side = new DockPanel { Background = Side };
        var head = new StackPanel { Margin = new Thickness(22, 20, 22, 14) };
        var logo = T("", 29, Text1, FontWeights.Black, 0); logo.Inlines.Add(new System.Windows.Documents.Run("Open")); logo.Inlines.Add(new System.Windows.Documents.Run("Neutron") { Foreground = Accent });
        head.Children.Add(logo); head.Children.Add(T("Version " + Version, 11, Text2, FontWeights.Normal, 8));
        DockPanel.SetDock(head, Dock.Top); side.Children.Add(head); list.Margin = new Thickness(22, 0, 22, 14);
        side.Children.Add(new ScrollViewer { Content = list, VerticalScrollBarVisibility = ScrollBarVisibility.Auto }); grid.Children.Add(side); Grid.SetColumn(page, 1); page.ClipToBounds = true; grid.Children.Add(page); Content = grid;
        foreach (var g in games)
        {
            Art.Load(g, DiscDir(g)); var sp = new StackPanel(); g.Banner = new Border { Height = 104, CornerRadius = new CornerRadius(9, 9, 0, 0) }; sp.Children.Add(g.Banner);
            var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(14, 5, 10, 8) }; g.Dot = new Ellipse { Width = 8, Height = 8, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 2, 8, 0) }; g.State = T("", 13, Text2, FontWeights.Normal, 0); row.Children.Add(g.Dot); row.Children.Add(g.State); sp.Children.Add(row);
            var c = new Border { Child = new Border { Child = sp, Background = Card, CornerRadius = new CornerRadius(9) }, Margin = new Thickness(0, 0, 0, 14), CornerRadius = new CornerRadius(12), Cursor = System.Windows.Input.Cursors.Hand, BorderThickness = new Thickness(3), Focusable = true };
            System.Windows.Automation.AutomationProperties.SetName(c, g.Title);
            var gg = g; c.MouseLeftButtonUp += (s, e) => Select(gg); c.KeyDown += (s, e) => { if (e.Key == System.Windows.Input.Key.Enter || e.Key == System.Windows.Input.Key.Space) { Select(gg); e.Handled = true; } };
            c.GotKeyboardFocus += (s, e) => { if (gg != cur) c.BorderBrush = Text2; }; c.LostKeyboardFocus += (s, e) => { if (gg != cur) c.BorderBrush = Brushes.Transparent; };
            g.Card = c; list.Children.Add(c); Paint(g);
        }
        Closing += (s, e) => { if (busy && building != null && MessageBox.Show(this, "OpenNeutron is still working. Stop and close?", "OpenNeutron", MessageBoxButton.YesNo) != MessageBoxResult.Yes) { e.Cancel = true; return; } if (building != null) try { Process.Start(new ProcessStartInfo("taskkill", "/T /F /PID " + building.Id) { UseShellExecute = false, CreateNoWindow = true }); } catch { } if (WindowState == WindowState.Normal) Set("window", string.Format(System.Globalization.CultureInfo.InvariantCulture, "{0:0},{1:0},{2:0},{3:0}", Left, Top, Width, Height)); };
        foreach (var g in games) TakeOver(g);
        Select(games.FirstOrDefault(g => g.Id == Get("last", "")) ?? games[0]);
    }

    void Restore()
    {
        var p = Get("window", "").Split(','); double x, y, w, h; var inv = System.Globalization.CultureInfo.InvariantCulture; var st = System.Globalization.NumberStyles.Float;
        if (p.Length != 4 || !double.TryParse(p[0], st, inv, out x) || !double.TryParse(p[1], st, inv, out y) || !double.TryParse(p[2], st, inv, out w) || !double.TryParse(p[3], st, inv, out h)) return;
        if (x + 100 < SystemParameters.VirtualScreenLeft || y < SystemParameters.VirtualScreenTop - 10 || x > SystemParameters.VirtualScreenLeft + SystemParameters.VirtualScreenWidth - 100 || y > SystemParameters.VirtualScreenTop + SystemParameters.VirtualScreenHeight - 100) return;
        WindowStartupLocation = WindowStartupLocation.Manual; Left = x; Top = y; Width = w; Height = h;
    }

    string Get(string k, string d) { string v; return cfg.TryGetValue(k, out v) ? v : d; }
    void Set(string k, string v) { cfg[k] = v; Directory.CreateDirectory(Home); File.WriteAllLines(Ini, cfg.Select(x => x.Key + "=" + x.Value)); }
    static string GameDir(Game g) { return Path.Combine(Home, "games", g.Id); }
    static string DiscDir(Game g) { return Path.Combine(GameDir(g), "disc"); }
    string Street() { return Path.Combine(Home, "games", "GJYE78", "disc", "files", "Data", "NhoodN.pak"); }
    string NewJimmy() { return Path.Combine(Home, "games", "GJYE78", "disc", "files", "Data", "common.pak"); }
    static string ExePath(Game g) { return Path.Combine(GameDir(g), g.Exe); }
    static bool HasExe(Game g) { return File.Exists(ExePath(g)); }
    static bool HasPort(Game g) { return File.Exists(Path.Combine(Root, "games", Path.GetFileNameWithoutExtension(g.Exe), "game.h")); }
    static string Built(Game g) { string f = Path.Combine(GameDir(g), "version.txt"); return File.Exists(f) ? File.ReadAllText(f).Trim() : ""; }
    static bool HasDisc(Game g) { return File.Exists(Path.Combine(DiscDir(g), "sys", "main.dol")); }

    static TextBlock T(string s, double size, Brush b, FontWeight w, double top) { return new TextBlock { Text = s, FontSize = size, Foreground = b, FontWeight = w, Margin = new Thickness(0, top, 0, 0), TextWrapping = TextWrapping.Wrap }; }
    // Artwork as a card banner: background picture with the logo on it, or the title in words until a disc is added
    void Paint(Game g)
    {
        var gr = new Grid(); g.Banner.Background = g.Back != null ? (Brush)new ImageBrush(g.Back) { Stretch = Stretch.UniformToFill } : new LinearGradientBrush(Color.FromRgb(38, 48, 92), Color.FromRgb(70, 34, 84), 30);
        if (g.Logo != null) gr.Children.Add(new Image { Source = g.Logo, Margin = new Thickness(26, 6, 26, 6), Effect = new DropShadowEffect { BlurRadius = 10, ShadowDepth = 0, Opacity = .9 } });
        else gr.Children.Add(new TextBlock { Text = g.Title, FontSize = 18, FontWeight = FontWeights.Bold, Foreground = Text1, TextWrapping = TextWrapping.Wrap, TextAlignment = TextAlignment.Center, HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(14) });
        g.Banner.Child = gr; bool ok = HasExe(g) && HasDisc(g); g.Dot.Fill = ok ? Good : Off; g.State.Text = ok ? "Ready to play" : !HasPort(g) ? "Planned" : HasDisc(g) ? "Ready to build" : "Add your disc"; g.Banner.Opacity = g == cur || ok ? 1 : .75; g.State.Foreground = g == cur ? Text1 : Text2;
    }
    static UIElement Atom()
    {
        var c = new Canvas { Width = 54, Height = 46 };
        for (int i = 0; i < 3; i++) { var e = new Ellipse { Width = 50, Height = 18, Stroke = i == 0 ? Accent : Text1, StrokeThickness = 3, RenderTransformOrigin = new Point(.5, .5), RenderTransform = new RotateTransform(i * 60) }; Canvas.SetLeft(e, 2); Canvas.SetTop(e, 14); c.Children.Add(e); }
        var n = new Ellipse { Width = 11, Height = 11, Fill = Accent }; Canvas.SetLeft(n, 21.5); Canvas.SetTop(n, 17.5); c.Children.Add(n); return c;
    }
    static Button Btn(string s, bool main)
    {
        var b = new Button { Content = s, FontSize = main ? 20 : 14, FontWeight = main ? FontWeights.Black : FontWeights.Normal, Foreground = Text1, Background = main ? Accent : Panel, BorderBrush = main ? Accent : Panel, BorderThickness = new Thickness(1), Padding = main ? new Thickness(46, 12, 46, 13) : new Thickness(18, 9, 18, 10), Margin = new Thickness(0, 0, 10, 0), Cursor = System.Windows.Input.Cursors.Hand };
        var t = new ControlTemplate(typeof(Button)); var f = new FrameworkElementFactory(typeof(Border), "bd"); f.SetValue(Border.CornerRadiusProperty, new CornerRadius(8));
        foreach (var p in new[] { Tuple.Create(Border.BackgroundProperty, Control.BackgroundProperty), Tuple.Create(Border.BorderBrushProperty, Control.BorderBrushProperty), Tuple.Create(Border.BorderThicknessProperty, Control.BorderThicknessProperty), Tuple.Create(Border.PaddingProperty, Control.PaddingProperty) }) f.SetValue(p.Item1, new TemplateBindingExtension(p.Item2));
        var cp = new FrameworkElementFactory(typeof(ContentPresenter)); cp.SetValue(HorizontalAlignmentProperty, HorizontalAlignment.Center); cp.SetValue(VerticalAlignmentProperty, VerticalAlignment.Center); f.AppendChild(cp); t.VisualTree = f;
        var hv = new Trigger { Property = IsMouseOverProperty, Value = true }; hv.Setters.Add(new Setter(OpacityProperty, .85)); t.Triggers.Add(hv);
        var fo = new Trigger { Property = IsKeyboardFocusedProperty, Value = true }; fo.Setters.Add(new Setter(Border.BorderBrushProperty, B("#FFFFFF"), "bd")); t.Triggers.Add(fo);
        var di = new Trigger { Property = IsEnabledProperty, Value = false }; di.Setters.Add(new Setter(OpacityProperty, .4)); t.Triggers.Add(di); b.Template = t; return b;
    }

    void Select(Game g)
    {
        if (busy) return; if (g != cur) settings = false; cur = g; Set("last", g.Id);
        foreach (var x in games) { x.Card.BorderBrush = x == g ? Accent : Brushes.Transparent; Paint(x); }
        page.Children.Clear(); page.Background = new LinearGradientBrush(Color.FromRgb(38, 48, 92), Color.FromRgb(70, 34, 84), 45);
        if (g.Back != null) { var im = new Image { Source = g.Back, Stretch = Stretch.UniformToFill, HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center }; RenderOptions.SetBitmapScalingMode(im, BitmapScalingMode.HighQuality); page.Children.Add(im); }
        if (settings) page.Children.Add(new Border { Background = B("#D8101018") });
        else if (g.Logo != null) { var li = new Image { Source = g.Logo, Width = g.Id == "GJYE78" ? 560 : 400, HorizontalAlignment = g.Id == "GJYE78" ? HorizontalAlignment.Center : HorizontalAlignment.Right, VerticalAlignment = g.Id == "GJYE78" ? VerticalAlignment.Center : VerticalAlignment.Top, Margin = g.Id == "GJYE78" ? new Thickness(20, 0, 20, 90) : new Thickness(0, 14, 14, 0), Effect = new DropShadowEffect { BlurRadius = 26, ShadowDepth = 0, Opacity = .9 } }; RenderOptions.SetBitmapScalingMode(li, BitmapScalingMode.HighQuality); page.Children.Add(li); }
        else { var tt = T(g.Title, 40, Text1, FontWeights.Black, 0); tt.Margin = new Thickness(40, 44, 40, 0); page.Children.Add(tt); }
        page.Children.Add(new Border { Height = 260, VerticalAlignment = VerticalAlignment.Bottom, IsHitTestVisible = false, Background = new LinearGradientBrush(Color.FromArgb(0, 10, 10, 14), Color.FromArgb(235, 10, 10, 14), 90) });
        var foot = new StackPanel { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(30, 0, 30, 14) };
        var row = new WrapPanel(); play = Btn("Play", true); play.Width = 210; play.Height = 56; play.Click += (s, e) => { if (HasExe(cur) && Built(cur) == Version) Play(); else Build(); }; var set = Btn(settings ? "Close settings" : "Settings", false); set.Width = 130; set.Height = 56; set.IsEnabled = HasPort(g); set.Click += (s, e) => { settings = !settings; Select(cur); };
        again = Btn("Build again", false); again.Width = 130; again.Height = 56; again.Click += (s, e) => Build(); row.Children.Add(play); row.Children.Add(set); row.Children.Add(again); foot.Children.Add(row); foot.Children.Add(bar = new ProgressBar { Height = 4, IsIndeterminate = true, Margin = new Thickness(0, 12, 0, 0), Foreground = Accent, Background = Panel, BorderThickness = new Thickness(0), Visibility = Visibility.Collapsed });
        var low = new DockPanel { Margin = new Thickness(0, 14, 0, 0) }; disc = Btn("", false); disc.Padding = new Thickness(12, 5, 12, 6); disc.FontSize = 13.5; disc.FontWeight = FontWeights.Normal; disc.Click += (s, e) => AddDisc(); low.Children.Add(disc); low.Children.Add(status = T("", 13.5, Text1, FontWeights.Normal, 0)); status.VerticalAlignment = VerticalAlignment.Center; foot.Children.Add(low); page.Children.Add(foot);
        if (settings) page.Children.Add(new ScrollViewer { Content = Settings(g), Margin = new Thickness(40, 34, 40, 150), VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        Refresh(null);
    }
    StackPanel form;
    UIElement Settings(Game g)
    {
        form = new StackPanel(); form.Children.Add(T("Settings", 28, Text1, FontWeights.Bold, 0)); form.Children.Add(T("You can change these during play too: F1, or the View / Create button of a controller.", 14, Text2, FontWeights.Normal, 6)); form.Children.Add(T("Picture", 17, Text1, FontWeights.SemiBold, 22));
        Choice("Sharpness", g.Id + ".scale", "5", new[] { "1", "3", "4", "5", "6" }, new[] { "Original", "1080p", "1440p", "4K", "4K, extra smooth" });
        Choice("Shape", g.Id + ".wide", "1", new[] { "1", "0" }, new[] { "16:9", "Original (4:3)" });
        Choice("Movement", g.Id + ".motion", "1", new[] { "1", "0" }, new[] { "Smooth", "Original" });
        if (g.Id == "GJNE78") {
        Choice("Jimmy", g.Id + ".jimmy", "1", new[] { "0", "1" }, new[] { "Original", "Attack of the Twonkies" });
        form.Children.Add(T(File.Exists(NewJimmy()) ? "Attack of the Twonkies uses the more detailed Jimmy from that game." : "The more detailed Jimmy comes from your own Attack of the Twonkies disc. Add that disc to use him.", 13, Text2, FontWeights.Normal, 4));
        Choice("View outside", g.Id + ".outside", "1", new[] { "1", "2", "0" }, new[] { "Neighborhood, enhanced", "Neighborhood", "Painted picture" });
        form.Children.Add(T(File.Exists(Street()) ? "What you see through the windows of Jimmy's house. The neighborhood is the real one from Attack of the Twonkies. Enhanced adds sunlight, grass, leaves and depth." : "The real neighborhood outside the windows comes from your own Attack of the Twonkies disc. Add that disc to see it.", 13, Text2, FontWeights.Normal, 4));
        }
        Choice("Frame rate", g.Id + ".fps", "120", new[] { "60", "120", "240" }, new[] { "Original (60)", "120", "240" });
        form.Children.Add(T("120 and 240 draw extra pictures between the game's own 60. The game itself runs at its normal speed. Needs a display that fast.", 13, Text2, FontWeights.Normal, 4));
        Choice("Window", g.Id + ".full", "0", new[] { "0", "1" }, new[] { "As I left it", "Full screen" });
        Choice("Textures", g.Id + ".textures", "0", new[] { "0", "1" }, new[] { "Original", "Upscaled" }, v => { if (v == "1" && !Textures.Ready(GameDir(g))) Upscale(g, false); });
        form.Children.Add(T(Textures.Ready(GameDir(g)) ? "Upscaled textures are ready. The choice applies the next time you play." : "Upscaled makes sharper textures from your own disc. That takes a few minutes, once.", 13, Text2, FontWeights.Normal, 4));
        Choice("Movies", g.Id + ".movies", "0", new[] { "0", "1" }, new[] { "Original", "Upscaled to 4K" }, v => { if (v == "1" && !Movies.Ready(GameDir(g))) Upscale(g, true); });
        form.Children.Add(T(Movies.Ready(GameDir(g)) ? "The 4K movies are ready. The choice applies the next time you play." : "Upscaled makes 4K versions of the movies from your own disc. That takes an hour or so, once. If you stop it, it goes on from there the next time you choose it.", 13, Text2, FontWeights.Normal, 4));
        form.Children.Add(T("Controls", 17, Text1, FontWeights.SemiBold, 26));
        Choice("Button icons", g.Id + ".buttons", "auto", new[] { "auto", "keyboard", "xbox", "playstation", "gamecube" }, new[] { "What I play with", "Keyboard", "Xbox", "PlayStation", "GameCube" });
        Choice("Vibration", g.Id + ".rumble", "1", new[] { "1", "0" }, new[] { "On", "Off" });
        Choice("Left / right", g.Id + ".invertx", "0", new[] { "0", "1" }, new[] { "Normal", "Inverted" });
        Choice("Up / down", g.Id + ".inverty", "0", new[] { "0", "1" }, new[] { "Normal", "Inverted" });
        form.Children.Add(T("Which way the camera turns with the right stick or the mouse.", 13, Text2, FontWeights.Normal, 4));
        Choice("Mouse speed", g.Id + ".mouse", "100", new[] { "25", "50", "75", "100", "125", "150", "200", "300" }, new[] { "25%", "50%", "75%", "100%", "125%", "150%", "200%", "300%" });
        form.Children.Add(T("Xbox and PlayStation controllers work as soon as they are connected, including during play.", 14, Text2, FontWeights.Normal, 8));
        form.Children.Add(T("Keyboard and mouse: WASD to move, Space to jump, F or left click to use or kick, E to talk or interact, Q to drop or for the hypercube, Tab, R and Shift for the other buttons, arrows for menus and gadgets, Enter or Esc to pause, F11 for full screen. Click in the game to turn the camera with the mouse (or use I J K L); Esc gives the mouse back.", 14, Text2, FontWeights.Normal, 6));
        form.Children.Add(T("Game", 17, Text1, FontWeights.SemiBold, 26));
        Choice("Volume", g.Id + ".volume", "100", new[] { "0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100" }, new[] { "Off", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%" });
        if (g.Id == "GJYE78") { Choice("Tutorials", g.Id + ".hints", "1", new[] { "1", "0" }, new[] { "On", "Off" }); form.Children.Add(T("Off skips the lessons about the controls. Doors, pickups and points stay as they are.", 13, Text2, FontWeights.Normal, 4)); }
        return form;
    }
    void Choice(string label, string key, string def, string[] vals, string[] names, Action<string> chosen = null)
    {
        var row = new DockPanel { Margin = new Thickness(0, 12, 0, 0) }; var l = T(label, 14, Text2, FontWeights.Normal, 0); l.Width = 96; l.VerticalAlignment = VerticalAlignment.Center; row.Children.Add(l); var wp = new WrapPanel(); row.Children.Add(wp); var all = new List<Button>();
        Action paint = () => { for (int i = 0; i < all.Count; i++) { bool on = Get(key, def) == vals[i]; all[i].Background = on ? Panel : Brushes.Transparent; all[i].BorderBrush = on ? Accent : Line; } };
        for (int i = 0; i < vals.Length; i++) { var b = Btn(names[i], false); b.FontWeight = FontWeights.Normal; b.Padding = new Thickness(13, 6, 13, 7); b.Margin = new Thickness(0, 0, 8, 6); var v = vals[i]; b.Click += (s, e) => { if (busy) return; Set(key, v); paint(); if (chosen != null) chosen(v); }; all.Add(b); wp.Children.Add(b); }
        paint(); form.Children.Add(row);
    }
    void Refresh(string msg)
    {
        bool ex = HasExe(cur), port = HasPort(cur), dk = HasDisc(cur), run = running != null, now = ex && Built(cur) == Version; play.IsEnabled = port && dk && !busy && !run; again.Visibility = now || (ex && busy) ? Visibility.Visible : Visibility.Collapsed; again.IsEnabled = !busy && !run && dk; disc.IsEnabled = !busy && !run; bar.Visibility = busy ? Visibility.Visible : Visibility.Collapsed;
        disc.Content = dk ? "Change disc…" : "Choose disc…"; play.Content = busy ? "Working…" : run ? "Running" : !ex && port ? "Build" : ex && !now ? "Update game" : "Play";
        status.Text = msg ?? (!port ? cur.Note : dk ? Get(cur.Id + ".disc", "Disc added") + (ex ? "" : ".  Press Build: it takes several minutes, once.") : "Add your own disc image of this game (ISO, RVZ, GCM, CISO or WBFS).");
    }

    async void AddDisc()
    {
        var d = new Microsoft.Win32.OpenFileDialog { Title = "Choose your disc image of " + cur.Title, Filter = "GameCube disc images|*.iso;*.gcm;*.rvz;*.wia;*.ciso;*.gcz;*.wbfs|All files|*.*" };
        if (d.ShowDialog(this) != true) return; var g = cur; busy = true; Refresh("Reading the disc image…");
        string err = await Task.Run(() => Extract(d.FileName, g)); busy = false; if (err == null) { Set(g.Id + ".disc", Path.GetFileName(d.FileName)); Art.Load(g, DiscDir(g)); Select(g); } else Refresh(err);
    }
    // Extracts into a temporary folder and only replaces the previous copy once the disc is verified
    static string Extract(string image, Game g)
    {
        string tool = Path.Combine(Root, "nodtool.exe"), tmp = Path.Combine(GameDir(g), "disc.new"), dir = DiscDir(g);
        try
        {
            if (!File.Exists(tool)) return "nodtool.exe is missing next to the launcher.";
            Directory.CreateDirectory(GameDir(g)); if (Directory.Exists(tmp)) Directory.Delete(tmp, true);
            var p = Process.Start(new ProcessStartInfo(tool, "--no-color -L warn extract -q \"" + image + "\" \"" + tmp + "\"") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true });
            string e = p.StandardError.ReadToEnd(); p.WaitForExit();
            string boot = Path.Combine(tmp, "sys", "boot.bin"); if (p.ExitCode != 0 || !File.Exists(boot)) return "That file could not be read as a disc image. " + e.Trim();
            string id; using (var f = File.OpenRead(boot)) { var b = new byte[6]; f.Read(b, 0, 6); id = Encoding.ASCII.GetString(b); }
            if (id != g.Id) { Directory.Delete(tmp, true); return "That disc is a different game or region (" + id + "). This one needs " + g.Id + ", the USA version of " + g.Title + "."; }
            if (Directory.Exists(dir)) Directory.Delete(dir, true); Directory.Move(tmp, dir); return null;
        }
        catch (Exception x) { return "The disc could not be prepared: " + x.Message; }
    }
    // Runs scripts/build.ps1, which translates and compiles the game from the player's disc files. Progress comes from its output.
    async void Build()
    {
        var g = cur; busy = true; Refresh("Preparing…"); string log = Path.Combine(GameDir(g), "build.log"), last = "", fail = ""; int code = -1;
        int jobs = Math.Max(2, Math.Min(8, Environment.ProcessorCount / 2)); var step = new System.Text.RegularExpressions.Regex(@"^\[(\d+)/(\d+)\]");
        try
        {
            string args = string.Format("-NoProfile -ExecutionPolicy Bypass -File \"{0}\" -DiscDir \"{1}\" -WorkDir \"{2}\" -Game {3} -Jobs {4}", Path.Combine(Root, "scripts", "build.ps1"), DiscDir(g), GameDir(g), Path.GetFileNameWithoutExtension(g.Exe), jobs);
            var p = new Process { StartInfo = new ProcessStartInfo("powershell.exe", args) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true } };
            using (var w = new StreamWriter(log))
            {
                DataReceivedEventHandler on = (s, e) =>
                {
                    if (e.Data == null) return; lock (w) { w.WriteLine(e.Data); w.Flush(); } var m = step.Match(e.Data);
                    if (e.Data.StartsWith("ERROR: ")) fail = e.Data.Substring(7);
                    Dispatcher.BeginInvoke((Action)(() => { if (!busy) return; if (m.Success) { bar.IsIndeterminate = false; bar.Maximum = double.Parse(m.Groups[2].Value); bar.Value = double.Parse(m.Groups[1].Value); status.Text = last + " " + m.Groups[1].Value + " of " + m.Groups[2].Value; } else if (e.Data.StartsWith("STEP: ")) { last = e.Data.Substring(6); bar.IsIndeterminate = true; status.Text = last; } }));
                };
                p.OutputDataReceived += on; p.ErrorDataReceived += on; p.Start(); building = p; p.BeginOutputReadLine(); p.BeginErrorReadLine(); await Task.Run(() => p.WaitForExit()); code = p.ExitCode;
            }
            if (code == 0) File.WriteAllText(Path.Combine(GameDir(g), "version.txt"), Version);
        }
        catch (Exception x) { fail = x.Message; }
        building = null; busy = false; Select(g); if (code != 0) Refresh(fail != "" ? fail : "The build stopped. Details are in " + log + ".");
    }
    void Say(string t, double v) { Dispatcher.BeginInvoke((Action)(() => { if (!busy) return; status.Text = t + (v >= 0 ? string.Format("  {0:0}%", v * 100) : ""); bar.IsIndeterminate = v < 0; bar.Maximum = 1; if (v >= 0) bar.Value = v; })); }
    async void Upscale(Game g, bool movies)
    {
        string key = g.Id + (movies ? ".movies" : ".textures"), ask = movies ? "Make 4K versions of the movies from your disc now?\n\nThis takes an hour or so, keeps your graphics card busy and needs about 10 GB of space while it works (up to 5 GB afterwards)." : "Make sharper textures from your disc now?\n\nThis takes a few minutes, keeps your graphics card busy and needs about 3 GB of space while it works (about 1 GB afterwards).";
        string no = !HasExe(g) || Built(g) != Version ? "Build the game first, then choose Upscaled again." : running != null ? "Close the game first, then choose Upscaled again." : null;
        if (no == null && MessageBox.Show(this, ask + " The first time, it downloads the free upscaler Real-ESRGAN (43 MB) from GitHub.", "OpenNeutron", MessageBoxButton.YesNo) != MessageBoxResult.Yes) no = "";
        if (no != null) { Set(key, "0"); Select(g); if (no != "") Refresh(no); return; }
        busy = true; Refresh("Preparing the upscaler…"); play.Content = "Working…";
        string e = await Task.Run(() => MakeSharper(g, movies, Say, p => building = p));
        building = null; busy = false; if (e != null) Set(key, "0"); Select(g); Refresh(e ?? (movies ? "The 4K movies are ready." : "Upscaled textures are ready."));
    }
    static string MakeSharper(Game g, bool movies, Action<string, double> say, Action<Process> started)
    {
        try
        {
            string tool = Path.Combine(Home, "upscaler"), last = "";
            var p = Process.Start(new ProcessStartInfo("powershell.exe", string.Format("-NoProfile -ExecutionPolicy Bypass -File \"{0}\" -Dir \"{1}\"", Path.Combine(Root, "scripts", "get-upscaler.ps1"), tool)) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true });
            started(p); last = p.StandardOutput.ReadToEnd().Trim(); p.WaitForExit(); started(null); if (p.ExitCode != 0) return last.Replace("ERROR: ", "");
            if (movies) return Movies.Make(GameDir(g), ExePath(g), DiscDir(g), tool, say, started);
            new Textures(GameDir(g), ExePath(g), DiscDir(g), tool, say, started).Make(); return null;
        }
        catch (Exception x) { while (x is AggregateException) x = x.InnerException; return x.Message; }
    }
    Process building;
    // What the player chose. Upscaled textures and movies and the newer Jimmy are always named when they exist, so that they can be switched during play.
    string Args(Game g)
    {
        string dir = GameDir(g), id = g.Id + "."; Func<string, string, bool> on = (k, d) => Get(id + k, d) == "1";
        var a = new List<string> { "--disc", Quote(DiscDir(g)), "--save", Quote(Path.Combine(dir, "save")), "--log", Quote(Path.Combine(dir, "game.log")), "--scale", Get(id + "scale", "5"), "--fps", Get(id + "fps", "120"), "--buttons", Get(id + "buttons", "auto"), "--mouse-speed", Get(id + "mouse", "100"), "--volume", Get(id + "volume", "100") };
        if (on("wide", "1")) a.Add("--wide"); if (on("full", "0")) a.Add("--fullscreen"); if (!on("motion", "1")) a.Add("--original-animation"); if (!on("rumble", "1")) a.Add("--no-rumble");
        if (on("invertx", "0")) a.Add("--invert-x"); if (on("inverty", "0")) a.Add("--invert-y"); if (g.Id == "GJYE78" && !on("hints", "1")) a.Add("--no-hints");
        if (g.Id == "GJNE78" && File.Exists(NewJimmy())) { a.Add("--jimmy"); a.Add(Quote(NewJimmy())); if (!on("jimmy", "1")) a.Add("--jimmy-off"); }
        if (g.Id == "GJNE78" && File.Exists(Street())) { a.Add("--outside"); a.Add(Quote(Street())); string v = Get(id + "outside", "1"), sharp = Path.Combine(Home, "games", "GJYE78"); if (v == "0") a.Add("--outside-off"); if (v == "2") a.Add("--outside-plain"); if (Textures.Ready(sharp)) { a.Add("--outside-textures"); a.Add(Quote(Textures.Dir(sharp))); } }
        if (Textures.Ready(dir)) { a.Add("--textures"); a.Add(Quote(Textures.Dir(dir))); if (!on("textures", "0")) a.Add("--textures-off"); }
        if (Directory.Exists(Movies.Dir(dir))) { a.Add("--movies"); a.Add(Quote(Movies.Dir(dir))); if (!on("movies", "0")) a.Add("--movies-off"); }
        return string.Join(" ", a);
    }
    static string Quote(string p) { return "\"" + p + "\""; }
    // Settings changed during play: the game leaves them next to the save
    void TakeOver(Game g)
    {
        string f = Path.Combine(GameDir(g), "save", "settings.txt");
        try { if (!File.Exists(f)) return; foreach (var l in File.ReadAllLines(f)) { int n = l.IndexOf('='); if (n > 0) Set(g.Id + "." + l.Substring(0, n), l.Substring(n + 1)); } File.Delete(f); } catch (IOException) { } catch (UnauthorizedAccessException) { }
    }
    async void Play()
    {
        var g = cur;
        if (Get(g.Id + ".textures", "0") == "1" && Textures.Old(GameDir(g)))      // from an earlier version: a few seconds of work
        {
            busy = true; Refresh("Adding detail to the textures…"); play.Content = "Working…"; string e = await Task.Run(() => MakeSharper(g, false, Say, p => building = p)); building = null; busy = false; Select(g); if (e != null) { Refresh(e); return; }
        }
        try { running = Process.Start(new ProcessStartInfo(ExePath(g), Args(g)) { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = GameDir(g) }); }
        catch (Exception x) { running = null; Refresh("The game could not start: " + x.Message); return; }
        running.EnableRaisingEvents = true; var p = running; Refresh("Have fun!"); WindowState = WindowState.Minimized;
        p.Exited += (s, e) => Dispatcher.BeginInvoke((Action)(() => { int c = p.ExitCode; running = null; TakeOver(g); WindowState = WindowState.Normal; Activate(); Select(cur); Refresh(c == 0 ? null : "The game stopped with an error. Details are in " + Path.Combine(GameDir(g), "game.log") + "."); }));
        if (p.HasExited) { running = null; WindowState = WindowState.Normal; Refresh("The game closed straight away. Details are in " + Path.Combine(GameDir(g), "game.log") + "."); }
    }
}
