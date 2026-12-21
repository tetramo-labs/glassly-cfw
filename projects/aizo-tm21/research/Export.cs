// Offline conversion only. Run alongside Downloader.exe and the SDK Settings folder.
// A foreground parent avoids the process-ID-zero error seen under CrossOver.
using System;
using System.Diagnostics;
using System.IO;
using System.Windows.Forms;

class Export
{
    [STAThread]
    static int Main()
    {
        string input = Path.GetFullPath("tm21.dcf");
        if (!File.Exists(input) || !File.Exists("Settings/standard.setting") ||
            !File.Exists("Downloader.exe") || File.Exists("tm21.fot"))
        {
            Console.Error.WriteLine("Check Downloader.exe, tm21.dcf and Settings/standard.setting. Move any prior tm21.fot first.");
            return 1;
        }

        using (var window = new Form { Text = "Glassly TM21 development export", Width = 420, Height = 110 })
        using (var timer = new Timer { Interval = 750 })
        {
            Process child = null;
            var status = new Label { Dock = DockStyle.Fill, Text = "Exporting tm21.dcf" };
            window.Controls.Add(status);
            timer.Tick += (sender, args) => {
                if (child == null)
                {
                    string options = "-o tm21.fot -i \"" + input + "\" -s .\\standard.setting";
                    child = Process.Start(new ProcessStartInfo(Path.GetFullPath("Downloader.exe"), options) {
                        UseShellExecute = false
                    });
                }
                else if (child.HasExited)
                {
                    Console.WriteLine("Downloader exited with code " + child.ExitCode);
                    child.Dispose();
                    timer.Stop();
                    window.Close();
                }
                else if (File.Exists("tm21.fot"))
                {
                    status.Text = "Output detected. Close Downloader when finished and verify the file separately.";
                }
            };
            window.Shown += (sender, args) => { window.Activate(); timer.Start(); };
            Application.Run(window);
        }
        return File.Exists("tm21.fot") ? 0 : 1;
    }
}
