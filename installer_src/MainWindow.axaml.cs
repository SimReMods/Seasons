using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using SeasonsInstaller.Services;

namespace SeasonsInstaller;

public partial class MainWindow : Window
{
    private const string ProductName = "The Sims: Seasons";

    private const string WebsiteUrl = "https://simremods.github.io/Seasons/";

    private static readonly Point[] ArcSlots =
    [
        new(224.5, 209.5), new(299.5, 252.5), new(362, 307), new(404.5, 369), new(427.5, 431),
    ];
    private static readonly Point ArcCentre = new(52, 553);
    private static Payload? _payload => Program.Payload;
    private string? _simsDir;
    private bool _busy;

    public MainWindow()
    {
        InitializeComponent();
        WebsiteButton.IsVisible = !string.IsNullOrWhiteSpace(WebsiteUrl);
        LayoutMenu();
        VersionText.Text = _payload is null ? "" : "v" + _payload.Version;
        _simsDir = SimsLocator.Detect();
        RefreshState();
    }

    public async Task SaveScreenshotAsync(string path)
    {
        await Task.Delay(500);
        var size = new PixelSize((int)Width, (int)Height);
        using var bitmap = new Avalonia.Media.Imaging.RenderTargetBitmap(size);
        bitmap.Render((Visual)Content!);
        using var file = File.Create(path);
        bitmap.Save(file);
    }

    private void RefreshState()
    {
        InstallButton.Label = _payload is null || _simsDir is null
            ? "Install"
            : ActionLabel(ModInstaller.GetAction(SafeReadState(_simsDir), _payload.Version));
        InstallButton.IsEnabled = !_busy && _payload is not null;
        PlayButton.IsEnabled = !_busy && _simsDir is not null && SimsLocator.FindGameExe(_simsDir) is not null;
        ReadmeButton.IsEnabled = !_busy;
        ExitButton.IsEnabled = !_busy;
    }

    private void LayoutMenu()
    {
        var buttons = new[] { InstallButton, PlayButton, WebsiteButton, ReadmeButton, ExitButton }
            .Where(b => b.IsVisible).ToArray();

        var polar = ArcSlots.Select(p =>
        {
            var d = p - ArcCentre;
            return (Angle: Math.Atan2(d.Y, d.X), Radius: Math.Sqrt(d.X * d.X + d.Y * d.Y));
        }).ToArray();

        for (var i = 0; i < buttons.Length; i++)
        {
            Point centre;
            if (buttons.Length == ArcSlots.Length)
                centre = ArcSlots[i];
            else
            {
                var t = buttons.Length == 1 ? 0 : (double)i / (buttons.Length - 1) * (polar.Length - 1);
                var k = Math.Min((int)t, polar.Length - 2);
                var f = t - k;
                var angle = polar[k].Angle + (polar[k + 1].Angle - polar[k].Angle) * f;
                var radius = polar[k].Radius + (polar[k + 1].Radius - polar[k].Radius) * f;
                centre = ArcCentre + new Vector(Math.Cos(angle) * radius, Math.Sin(angle) * radius);
            }

            var disc = buttons[i].DiscCentre;
            Canvas.SetLeft(buttons[i], Math.Round(centre.X - Controls.SimsButton.LabelColumnWidth - disc.X));
            Canvas.SetTop(buttons[i], Math.Round(centre.Y - disc.Y));
        }
    }

    private void OnDragWindow(object? sender, PointerPressedEventArgs e)
    {
        if (e.GetCurrentPoint(this).Properties.IsLeftButtonPressed)
            BeginMoveDrag(e);
    }

    private async void OnInstall(object? sender, RoutedEventArgs e)
    {
        if (_busy) return;
        if (_payload is null)
        {
            await AlertAsync("Installer damaged", Program.PayloadError ?? "The installer does not contain the game files.");
            return;
        }

        _busy = true;
        var setup = new SetupWindow(_payload, _simsDir);
        var closed = new TaskCompletionSource();
        setup.Closed += (_, _) => closed.TrySetResult();
        Hide();
        setup.Show();
        await closed.Task;
        _busy = false;

        if (setup.LaunchedGame)
        {
            Close();
            return;
        }
        _simsDir = setup.SelectedDir ?? _simsDir;
        Show();
        Activate();
        RefreshState();
    }

    private async void OnPlay(object? sender, RoutedEventArgs e)
    {
        if (_simsDir is null) return;
        if (SimsLocator.TryLaunch(_simsDir, out var error))
            Close();
        else
            await AlertAsync("Could not start the game", error ?? "Unknown error.");
    }

    private async void OnReadme(object? sender, RoutedEventArgs e)
    {
        string? edition = null;
        if (_simsDir is not null)
            edition = SafeReadState(_simsDir)?.Edition is { } ed && GameEdition.IsValid(ed) ? ed : GameEdition.Detect(_simsDir);
        var docs = _payload?.DocsFor(edition)
            .Where(d => !string.IsNullOrWhiteSpace(d.Text))
            .Select(d => d.Title.Length == 0 ? d.Text : $"=== {d.Title} ===\n\n{d.Text}")
            .ToList();
        var text = docs is { Count: > 0 } ? string.Join("\n\n----------------------------------------\n\n", docs) : "The package readme is not available.";
        if (edition is not null && _payload is { HasVariants: true })
            text = $"Game: {GameEdition.DisplayName(edition)} ({_simsDir})\nMods: {string.Join(", ", _payload.ModsFor(edition))}\n\n" + text;
        var intro = "Install copies the package into your The Sims folder, merging with the existing folders. " +
                    "Any Maxis file it replaces is backed up first, and Uninstall puts everything back.\n\n";
        await ShowDialogAsync("More Information", intro + text, "Close");
    }

    private void OnWebsite(object? sender, RoutedEventArgs e) => OpenUrl(WebsiteUrl);

    private async void OnMaxis(object? sender, RoutedEventArgs e) => await new AboutWindow().ShowDialog(this);

    private static void OpenUrl(string url)
    {
        if (string.IsNullOrWhiteSpace(url)) return;
        try { System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(url) { UseShellExecute = true }); }
        catch (Exception) {  }
    }

    private void OnExit(object? sender, RoutedEventArgs e) => Close();

    private static string ActionLabel(InstallAction action) => SetupWindow.ActionLabel(action);

    private static InstallState? SafeReadState(string dir)
    {
        try { return ModInstaller.ReadState(dir); }
        catch (Exception) { return null; }
    }

    private Task AlertAsync(string title, string text) => ShowDialogAsync(title, text, "OK");

    private async Task<bool> ConfirmAsync(string title, string text) =>
        await ShowDialogAsync(title, text, "Yes", "No") == 0;

    private async Task<int> ShowDialogAsync(string title, string text, params string[] buttons) =>
        (await ShowChoiceAsync(title, text, [], null, buttons)).Button;

    private Task<(int Choice, int Button)> ShowChoiceAsync(string title, string text,
        IReadOnlyList<(string Title, string Detail)> choices, string? highlight, params string[] buttons)
    {
        var tcs = new TaskCompletionSource<(int, int)>();
        DialogTitle.Text = title;
        DialogText.Text = text;
        DialogChoices.Children.Clear();
        for (var i = 0; i < choices.Count; i++)
        {
            var index = i;
            var selected = highlight is not null && string.Equals(choices[i].Detail, highlight, StringComparison.OrdinalIgnoreCase);
            var item = new Button
            {
                HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
                HorizontalContentAlignment = Avalonia.Layout.HorizontalAlignment.Left,
                Padding = new Thickness(12, 8),
                CornerRadius = new CornerRadius(8),
                BorderThickness = new Thickness(selected ? 2 : 1),
                BorderBrush = Avalonia.Media.Brush.Parse(selected ? "#14307A" : "#8FA8D0"),
                Background = Avalonia.Media.Brush.Parse("#FFFFFF"),
                Cursor = new Avalonia.Input.Cursor(Avalonia.Input.StandardCursorType.Hand),
                Content = new StackPanel
                {
                    Spacing = 2,
                    Children =
                    {
                        new TextBlock { Text = choices[i].Title, FontWeight = Avalonia.Media.FontWeight.Bold, FontSize = 14, Foreground = Avalonia.Media.Brush.Parse("#000086") },
                        new TextBlock { Text = choices[i].Detail, FontSize = 11, Foreground = Avalonia.Media.Brush.Parse("#33405C"), TextTrimming = Avalonia.Media.TextTrimming.PrefixCharacterEllipsis },
                    },
                },
            };
            item.Click += (_, _) =>
            {
                Overlay.IsVisible = false;
                tcs.TrySetResult((index, -1));
            };
            DialogChoices.Children.Add(item);
        }
        DialogButtons.Children.Clear();
        for (var i = 0; i < buttons.Length; i++)
        {
            var index = i;
            var button = new Button { Content = buttons[i] };
            if (this.TryFindResource("PillButton", out var theme) && theme is Avalonia.Styling.ControlTheme ct)
                button.Theme = ct;
            button.Click += (_, _) =>
            {
                Overlay.IsVisible = false;
                tcs.TrySetResult((-1, index));
            };
            DialogButtons.Children.Add(button);
        }
        Overlay.IsVisible = true;
        ((DialogChoices.Children.FirstOrDefault() ?? DialogButtons.Children[0]) as Button)?.Focus();
        return tcs.Task;
    }
}
