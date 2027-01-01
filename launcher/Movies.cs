// Has the game make 4K versions of its movies (see src/movie.cpp) and passes on how far it is.
using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;

static class Movies
{
    public static string Dir(string game) { return Path.Combine(game, "movies"); }
    public static bool Ready(string game) { return File.Exists(Path.Combine(Dir(game), "made.txt")); }
    public static string Make(string game, string exe, string disc, string tool, Action<string, double> say, Action<Process> started)
    {
        say("Upscaling the movies", 0); string error = null, line;
        var p = Process.Start(new ProcessStartInfo(exe, "--disc \"" + disc + "\" --make-movies \"" + Dir(game) + "\" \"" + tool + "\" --log \"" + Path.Combine(game, "movies.log") + "\"") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, WorkingDirectory = game });
        started(p); while ((line = p.StandardOutput.ReadLine()) != null)
        {
            var w = line.Split(' '); double v; if (w[0] == "ERROR:") error = line.Substring(7);
            if (w[0] == "PROGRESS" && w.Length > 1 && double.TryParse(w[1], NumberStyles.Float, CultureInfo.InvariantCulture, out v)) say("Upscaling the movies", v);
        }
        p.WaitForExit(); started(null); return p.ExitCode == 0 ? null : error ?? "The movies were not finished. Choose Upscaled to 4K again to go on.";
    }
}
