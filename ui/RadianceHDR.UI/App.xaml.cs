using System;
using System.IO;
using System.Windows;
using WpfApp = System.Windows.Application;
using WpfMessageBox = System.Windows.MessageBox;
using WpfResourceDictionary = System.Windows.ResourceDictionary;

namespace RadianceHDR.UI
{
    public partial class App : WpfApp
    {
        protected override void OnStartup(StartupEventArgs e)
        {
            DispatcherUnhandledException += (_, args) =>
            {
                LogCrash(args.Exception);
                WpfMessageBox.Show(
                    $"Radiance HDR encountered an error:\n\n{args.Exception.Message}\n\nDetails written to RadianceHDR.crash.log.",
                    "Radiance HDR",
                    MessageBoxButton.OK,
                    MessageBoxImage.Error);
                args.Handled = true;
                Shutdown(1);
            };

            AppDomain.CurrentDomain.UnhandledException += (_, args) =>
            {
                if (args.ExceptionObject is Exception ex)
                    LogCrash(ex);
            };

            base.OnStartup(e);
        }

        private static void LogCrash(Exception ex)
        {
            try
            {
                string logPath = Path.Combine(AppContext.BaseDirectory, "RadianceHDR.crash.log");
                File.WriteAllText(logPath, $"[{DateTime.Now:O}]\n{ex}\n");
            }
            catch
            {
            }
        }

        public void ApplyTheme(string themeName)
        {
            string source = string.Equals(themeName, "Day", StringComparison.OrdinalIgnoreCase)
                ? "Themes/RadianceDay.xaml"
                : "Themes/RadianceNight.xaml";

            var merged = Resources.MergedDictionaries;
            if (merged.Count > 0)
            {
                merged[0] = new WpfResourceDictionary { Source = new Uri(source, UriKind.Relative) };
            }
        }
    }
}
