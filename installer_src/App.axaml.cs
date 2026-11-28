using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;

namespace SeasonsInstaller;

public partial class App : Application
{
    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var args = desktop.Args ?? [];
            // --wizard opens the setup wizard directly (for screenshots / testing)
            Avalonia.Controls.Window window = args.Contains("--wizard") && Program.Payload is { } payload
                ? new SetupWindow(payload, Services.SimsLocator.Detect())
                : new MainWindow();
            desktop.MainWindow = window;
            var i = Array.IndexOf(args, "--screenshot");
            if (i >= 0 && i + 1 < args.Length)
                window.Opened += async (_, _) =>
                {
                    await (window is SetupWindow setup ? setup.SaveScreenshotAsync(args[i + 1])
                        : ((MainWindow)window).SaveScreenshotAsync(args[i + 1]));
                    desktop.Shutdown();
                };
            else
            {
                window.Opened += (_, _) => Services.Sounds.Play(Services.Sounds.Startup);

                Avalonia.Controls.Button.ClickEvent.AddClassHandler<Avalonia.Controls.Button>(
                    (_, _) => Services.Sounds.Play(Services.Sounds.Click));
            }
        }
        base.OnFrameworkInitializationCompleted();
    }
}
