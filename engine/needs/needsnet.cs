// A .NET Framework program for engine/needs/needs.cpp. Games made with XNA and many launchers are such programs.
using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;
using System.Xml.Linq;
using Microsoft.Win32;

static class NeedsNet {
    static int failures;

    static void Check(string name, Func<bool> test) {
        string answer;
        try {
            answer = test() ? "ok" : "failed";
        } catch (Exception e) {
            answer = "failed " + e.GetType().Name + ": " + e.Message.Split('\n')[0].Trim();
        }
        Console.WriteLine("  {0}={1}", name, answer);
        if (answer != "ok") failures++;
    }

    [DllImport("kernel32.dll")] static extern uint GetCurrentProcessId();

    [STAThread] static int Main() {
        Console.WriteLine("  .NET {0}, {1} bits", Environment.Version, IntPtr.Size * 8);
        Check("collections", () => Enumerable.Range(1, 100).Where(i => i % 3 == 0).Select(i => i * i).Sum() == 112761);
        Check("text", () => Regex.Replace("save 12 of 40", @"\d+", m => (int.Parse(m.Value) * 2).ToString()) == "save 24 of 80");
        Check("files", () => {
            var path = Path.GetTempFileName();
            File.WriteAllText(path, "<game><level n='7'/></game>");
            var level = (int)XDocument.Load(path).Root.Element("level").Attribute("n");
            File.Delete(path);
            return level == 7;
        });
        Check("threads", () => {
            var total = 0;
            var threads = new List<Thread>();
            for (var t = 0; t < 4; t++) threads.Add(new Thread(() => { for (var i = 0; i < 10000; i++) Interlocked.Increment(ref total); }));
            threads.ForEach(t => t.Start());
            threads.ForEach(t => t.Join());
            return total == 40000;
        });
        Check("Windows functions", () => GetCurrentProcessId() == System.Diagnostics.Process.GetCurrentProcess().Id);
        Check("pictures", () => {
            using (var picture = new Bitmap(32, 32))
            using (var graphics = Graphics.FromImage(picture)) {
                graphics.Clear(Color.Red);
                graphics.FillRectangle(Brushes.Blue, 0, 0, 16, 32);
                return picture.GetPixel(4, 4).ToArgb() == Color.Blue.ToArgb() && picture.GetPixel(28, 4).ToArgb() == Color.Red.ToArgb();
            }
        });
        Check("windows", () => {
            using (var form = new Form { Text = "needs", Width = 200, Height = 100 }) {
                form.Controls.Add(new Button { Text = "Play" });
                form.CreateControl();
                return form.Handle != IntPtr.Zero;
            }
        });
        // Launchers and installers look here before they start.
        Check("written into the registry", () => {
            using (var key = Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Microsoft\NET Framework Setup\NDP\v4\Full")) {
                return key != null && (int)key.GetValue("Install", 0) == 1;
            }
        });
        // Games made with XNA bring it as an installer, so a missing one is only written down.
        string xna;
        try {
            xna = Assembly.Load("Microsoft.Xna.Framework, Version=4.0.0.0, Culture=neutral, PublicKeyToken=842cf8be1de50553").GetName().Version.ToString();
        } catch (Exception) {
            xna = "not installed";
        }
        Console.WriteLine("  XNA={0}", xna);
        return failures == 0 ? 0 : 1;
    }
}
