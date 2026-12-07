using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using Classic.CommonControls.Dialogs;
using SeasonsInstaller.Services;

namespace SeasonsInstaller;

/// <summary>
/// Maximized setup wizard (install / upgrade / repair / remove), opened from the autorun menu.
/// </summary>
public partial class SetupWindow : Window
{
    private const string ProductName = "The Sims: Seasons";
    private const string WizardImages = "avares://SeasonsSetup/Assets/wizard/";
    private const string InstallImages = "avares://SeasonsSetup/Assets/install/";
    private const string FallbackImage = "avares://SeasonsSetup/Assets/background.png";

    private enum Step { Welcome, ChooseGame, Maintenance, Edition, Ready, ConfirmRemove, Progress, Finish }

    private readonly Payload _payload;
    private readonly Stack<Step> _history = new();
    private readonly List<Bitmap> _images = [];
    private readonly List<Uri> _slides = [];   // pictures shown while copying, each for 10 seconds
    private int _slideIndex;
    private readonly DispatcherTimer _slideshow = new() { Interval = TimeSpan.FromSeconds(10) };
    private Step _step;
    private int _imageIndex;

    private string? _target;
    private InstallState? _state;
    private InstallAction _action;
    private string? _edition;
    private bool _remove;
    private bool _running;
    private bool _backupDecisionPending;
    private TaskCompletionSource<bool>? _backupDecision;
    private CheckBox? _launchBox;
    private bool? _autoUpdate;   // update check box on the Ready page; null = not decided yet for this game folder

    /// <summary>Opt-in file for mods\seasons_autoupdater.dll (SimsModLoader): it checks GitHub for a newer Seasons
    /// release at game start only while this file is in the game folder.</summary>
    private const string AutoUpdateFile = "autoupdater.txt";
    private const string ManualInstallWarning =
        "Seasons seems to have been copied in by hand. Remove can't bring back the original game files unless you kept your own backup.";

    /// <summary>The game folder the user picked last (so the menu can follow it).</summary>
    public string? SelectedDir => _target;

    /// <summary>True when the user chose to start The Sims on the finish page.</summary>
    public bool LaunchedGame { get; private set; }

    public SetupWindow() : this(Program.Payload!, null) { }

    public SetupWindow(Payload payload, string? simsDir)
    {
        _payload = payload;
        _target = simsDir;
        InitializeComponent();
        LoadImages();
        try
        {
            // header logo: "The Sims Seasons" artwork from the menu background
            HeaderLogo.Source = new CroppedBitmap(new Bitmap(AssetLoader.Open(new Uri(FallbackImage))),
                new PixelRect(30, 2, 200, 150));
        }
        catch (Exception) { }
        _slideshow.Tick += (_, _) => ShowSlide(_slideIndex + 1);
        Show(Step.Welcome);
    }

    // ---------------------------------------------------------------- images

    private void LoadImages()
    {
        try
        {
            foreach (var uri in AssetLoader.GetAssets(new Uri(WizardImages), null)
                         .Where(u => u.AbsolutePath.EndsWith(".png", StringComparison.OrdinalIgnoreCase) ||
                                     u.AbsolutePath.EndsWith(".jpg", StringComparison.OrdinalIgnoreCase) ||
                                     u.AbsolutePath.EndsWith(".bmp", StringComparison.OrdinalIgnoreCase))
                         .OrderBy(u => u.AbsolutePath, StringComparer.OrdinalIgnoreCase))
                _images.Add(new Bitmap(AssetLoader.Open(uri)));
        }
        catch (Exception) { }
        if (_images.Count == 0)
            _images.Add(new Bitmap(AssetLoader.Open(new Uri(FallbackImage))));
    }

    private void ShowImage(int index)
    {
        _imageIndex = ((index % _images.Count) + _images.Count) % _images.Count;
        SideImage.Source = _images[_imageIndex];
    }

    // ---------------------------------------------------------------- navigation

    private void Show(Step step)
    {
        _step = step;
        ShowImage((int)step);
        BackButton.IsVisible = true;
        BackButton.IsEnabled = _history.Count > 0;
        NextButton.IsEnabled = true;
        NextButton.Content = "Next >";
        CancelButton.IsEnabled = true;
        CancelButton.IsVisible = true;

        switch (step)
        {
            case Step.Welcome: BuildWelcome(); break;
            case Step.ChooseGame: BuildChooseGame(); break;
            case Step.Maintenance: BuildMaintenance(); break;
            case Step.Edition: BuildEdition(); break;
            case Step.Ready: BuildReady(); break;
            case Step.ConfirmRemove: BuildConfirmRemove(); break;
        }
    }

    private void GoTo(Step next)
    {
        _history.Push(_step);
        Show(next);
    }

    private void OnBack(object? sender, RoutedEventArgs e)
    {
        if (_running || _history.Count == 0) return;
        Show(_history.Pop());
    }

    private async void OnNext(object? sender, RoutedEventArgs e)
    {
        if (_backupDecisionPending)
        {
            NextButton.IsEnabled = CancelButton.IsEnabled = false;
            var sure = await AskYesNoAsync("Your saved games will NOT be backed up.\n\n" +
                                           "Please back them up yourself before clicking Yes.\n\n" +
                                           "Continue without a backup?");
            NextButton.IsEnabled = CancelButton.IsEnabled = true;
            if (sure) _backupDecision?.TrySetResult(true);
            return;
        }
        if (_running) return;

        switch (_step)
        {
            case Step.Welcome:
                GoTo(Step.ChooseGame);
                break;

            case Step.ChooseGame:
                if (_target is null) return;
                if (ModInstaller.HasOldSetupInstall(_target))
                {
                    await ShowMessageAsync(ModInstaller.OldSetupMessage);
                    return;
                }
                try { _state = ModInstaller.ReadState(_target); }
                catch (Exception ex)
                {
                    SetError($"{ModInstaller.StateDir(_target)}\\state.json could not be read:\n{ErrorText.Describe(ex)}");
                    return;
                }
                _action = ModInstaller.GetAction(_state, _payload.Version);
                _edition = GameEdition.IsValid(_state?.Edition) ? _state!.Edition! : GameEdition.Detect(_target);
                _remove = false;
                _autoUpdate = null;
                GoTo(_state is not null ? Step.Maintenance : _payload.HasVariants ? Step.Edition : Step.Ready);
                break;

            case Step.Maintenance:
                GoTo(_remove ? Step.ConfirmRemove : _payload.HasVariants ? Step.Edition : Step.Ready);
                break;

            case Step.Edition:
                if (GameEdition.DetectFromFiles(_target!) is { } detected && detected != _edition)
                {
                    var sure = await AskYesNoAsync(
                        $"This folder looks like the {GameEdition.DisplayName(detected)} version, but you selected " +
                        $"{GameEdition.DisplayName(_edition)}.\n\nAre you sure you want to continue?");
                    if (!sure || _step != Step.Edition) return;
                }
                GoTo(Step.Ready);
                break;

            case Step.Ready:
            case Step.ConfirmRemove:
                if (SimsLocator.IsGameRunning())
                {
                    await ShowMessageAsync("The Sims is running. Please close the game, then click " + NextButton.Content + " again.");
                    return;
                }
                if (!_remove && _state is not null && VersionUtil.ResetsInterests(_state.Version, _payload.Version))
                {
                    if (!await AskYesNoAsync(VersionUtil.InterestResetQuestion(_state.Version)))
                    {
                        await ShowMessageAsync(VersionUtil.InterestResetAdvice(_payload.Version));
                        return;
                    }
                    if (_step != Step.Ready) return;
                }
                _history.Push(_step);
                await RunAsync();
                break;

            case Step.Finish:
                if (_launchBox?.IsChecked == true && _target is not null)
                    LaunchedGame = SimsLocator.TryLaunch(_target, out _);
                Close();
                break;
        }
    }

    private void OnCancel(object? sender, RoutedEventArgs e)
    {
        if (_backupDecisionPending)
        {
            _backupDecision?.TrySetResult(false);
            return;
        }
        if (_running) return;
        Close();
    }

    protected override void OnClosing(WindowClosingEventArgs e)
    {
        if (_running && !_backupDecisionPending) e.Cancel = true;
        else _backupDecision?.TrySetResult(false);
        base.OnClosing(e);
    }

    protected override void OnClosed(EventArgs e)
    {
        _slideshow.Stop();
        base.OnClosed(e);
    }

    // ---------------------------------------------------------------- pages

    private ContentControl _host = null!;

    /// <summary>Welcome / progress / finish style page: picture on the left, title above the text.</summary>
    private void SetExterior(string title, Control content)
    {
        InteriorLayout.IsVisible = false;
        InteriorHost.Content = null;
        ExteriorLayout.IsVisible = true;
        BrandLabel.IsVisible = false;
        ExteriorTitle.Text = title;
        ExteriorHost.Content = content;
        _host = ExteriorHost;
    }

    /// <summary>Regular page: white header band with a title and a short description.</summary>
    private void SetInterior(string title, string subtitle, Control content)
    {
        ExteriorLayout.IsVisible = false;
        ExteriorHost.Content = null;
        InteriorLayout.IsVisible = true;
        BrandLabel.IsVisible = true;
        HeaderTitle.Text = title;
        HeaderSubtitle.Text = subtitle;
        InteriorHost.Content = content;
        _host = InteriorHost;
    }

    private void SetError(string message)
    {
        var scroll = _host.Content as ScrollViewer;
        var panel = (scroll?.Content ?? _host.Content) as Panel;
        if (panel is DockPanel dock) panel = dock.Children.OfType<StackPanel>().LastOrDefault();
        if (panel is not null)
        {
            panel.Children.RemoveAll(panel.Children.Where(c => c.Tag as string == "error").ToList());
            panel.Children.Add(new TextBlock
            {
                Tag = "error", Text = message, TextWrapping = TextWrapping.Wrap,
                Foreground = Brushes.Firebrick, Margin = new Thickness(0, 6, 0, 0),
            });
            if (scroll is not null) Dispatcher.UIThread.Post(scroll.ScrollToEnd, DispatcherPriority.Background);
        }
    }

    private static TextBlock Para(string text, bool bold = false) => new()
    {
        Text = text,
        TextWrapping = TextWrapping.Wrap,
        FontWeight = bold ? FontWeight.Bold : FontWeight.Normal,
    };

    private static StackPanel Page(params Control[] children)
    {
        var panel = new StackPanel { Spacing = 10 };
        panel.Children.AddRange(children);
        return panel;
    }

    private void BuildWelcome()
    {
        SetExterior($"Welcome to the Setup Wizard for {ProductName}",
            Page(
                Para($"The Setup Wizard will install {ProductName} {_payload.Version} on your computer. " +
                     "To continue, click Next."),
                Para("It is strongly recommended that you close The Sims and all other programs before continuing."),
                Para("Your saved games will be backed up before any changes are made, and every original game file " +
                     "Setup replaces is kept so it can be restored when you remove Seasons.")));
    }

    private void BuildChooseGame()
    {
        var installs = SimsLocator.AllInstalls().ToList();
        if (_target is null && installs.Count > 0) _target = installs[0];

        var body = Page(
            Para($"Setup will install {ProductName} in the following folder."),
            Para("To install to this folder, click Next. To install to a different folder, click Browse and select " +
                 "another folder (the folder of The Sims that contains Sims.exe)."));

        if (installs.Count > 1)
        {
            var list = new ListBox { Height = 64 };
            foreach (var dir in installs)
            {
                var title = GameEdition.DisplayName(GameEdition.Detect(dir));
                if (SafeReadState(dir) is { } state) title += $" (Seasons {state.Version} installed)";
                list.Items.Add(new ListBoxItem { Tag = dir, Content = new TextBlock { Text = title, TextTrimming = TextTrimming.CharacterEllipsis } });
            }
            list.SelectedItem = list.Items.OfType<ListBoxItem>()
                .FirstOrDefault(i => string.Equals(i.Tag as string, _target, StringComparison.OrdinalIgnoreCase));
            list.SelectionChanged += (_, _) =>
            {
                if ((list.SelectedItem as ListBoxItem)?.Tag is not string dir) return;
                _target = dir;
                BuildChooseGame();
            };
            body.Children.Add(list);
        }

        var path = new TextBlock
        {
            Text = _target ?? "(no folder selected)",
            TextTrimming = TextTrimming.PrefixCharacterEllipsis,
        };
        var info = new TextBlock { TextTrimming = TextTrimming.CharacterEllipsis, Foreground = Brushes.DimGray };
        if (_target is not null)
        {
            if (!SimsLocator.LooksLikeSimsFolder(_target))
            {
                info.Text = "This folder does not look like a Sims folder.";
                info.Foreground = Brushes.Maroon;
            }
            else
                info.Text = GameEdition.DisplayName(GameEdition.Detect(_target)) +
                            (SafeReadState(_target) is { } st ? $"  -  Seasons {st.Version} installed" : "");
        }

        var browse = new Button { Content = "Browse...", Width = 92, Height = 26, VerticalAlignment = VerticalAlignment.Center };
        browse.Click += async (_, _) =>
        {
            if (await PickFolderAsync() is not { } picked) return;
            _target = picked;
            BuildChooseGame();
        };

        var row = new DockPanel();
        DockPanel.SetDock(browse, Dock.Right);
        row.Children.Add(browse);
        row.Children.Add(new StackPanel
        {
            Spacing = 2, Margin = new Thickness(0, 0, 10, 0), VerticalAlignment = VerticalAlignment.Center,
            Children = { path, info },
        });

        var page = new DockPanel();
        var group = GroupBox("Destination Folder", row);
        DockPanel.SetDock(group, Dock.Bottom);
        page.Children.Add(group);
        page.Children.Add(body);

        SetInterior("Choose Destination Location", "Select the copy of The Sims to install Seasons into.", page);
        NextButton.IsEnabled = _target is not null;
    }

    /// <summary>Windows-style group box: etched frame with the caption sitting on its top edge.</summary>
    private static Control GroupBox(string header, Control content) => new Panel
    {
        Children =
        {
            new Border
            {
                BorderBrush = new SolidColorBrush(Color.FromRgb(0xD5, 0xDF, 0xE5)),
                BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(3),
                Margin = new Thickness(0, 7, 0, 0), Padding = new Thickness(8, 14, 8, 8),
                Child = content,
            },
            new TextBlock
            {
                Text = header, Background = new SolidColorBrush(Color.FromRgb(0xF2, 0xF2, 0xF2)),
                Padding = new Thickness(2, 0), Margin = new Thickness(6, 0, 0, 0),
                HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Top,
            },
        },
    };

    private void BuildMaintenance()
    {
        var update = new RadioButton
        {
            GroupName = "maintenance", IsChecked = !_remove,
            Content = Option(_action switch
            {
                InstallAction.Upgrade => $"Upgrade to {_payload.Version}",
                InstallAction.Downgrade => $"Replace with older version {_payload.Version}",
                _ => "Repair",
            }, _action switch
            {
                InstallAction.Upgrade => "Install the new version over the installed one.",
                InstallAction.Downgrade => "The installed version is newer than this setup.",
                _ => "Reinstall the same version, restoring changed or missing files.",
            }),
        };
        var remove = new RadioButton
        {
            GroupName = "maintenance", IsChecked = _remove,
            Content = Option("Remove", $"Uninstall {ProductName} and restore the original game files."),
        };
        update.IsCheckedChanged += (_, _) => _remove = update.IsChecked != true;

        SetInterior("Program Maintenance", "Upgrade, repair, or remove the program.",
            Page(
                Para($"{ProductName} {_state!.Version} is already installed in this folder:\n{_target}"),
                Para("What would you like to do?"),
                update,
                remove));
    }

    private void BuildEdition()
    {
        var mods = new TextBlock { TextWrapping = TextWrapping.Wrap, Foreground = Brushes.Black };
        void UpdateMods()
        {
            var list = _payload.ModsFor(_edition!);
            mods.Text = list.Count > 0
                ? "Mods included: " + string.Join(", ", list.Select(Path.GetFileNameWithoutExtension))
                : "No mods are available for this game version.";
        }

        var page = Page(Para($"Setup detected this game version in {_target}. Change it if it is wrong; " +
                             "Seasons needs the matching mod files."));
        foreach (var ed in GameEdition.All)
        {
            var radio = new RadioButton { GroupName = "edition", Content = GameEdition.DisplayName(ed), IsChecked = ed == _edition };
            var value = ed;
            radio.IsCheckedChanged += (_, _) =>
            {
                if (radio.IsChecked != true) return;
                _edition = value;
                UpdateMods();
            };
            page.Children.Add(radio);
        }
        UpdateMods();
        page.Children.Add(mods);
        SetInterior("Game Version", "Choose which version of The Sims you have.", page);
    }

    private void BuildReady()
    {
        var verb = ActionLabel(_action);
        var lines = new List<string>
        {
            _state is null
                ? $"Setup is ready to install {ProductName} {_payload.Version}."
                : _action switch
                {
                    InstallAction.Upgrade => $"Setup is ready to upgrade {ProductName} from {_state.Version} to {_payload.Version}.",
                    InstallAction.Downgrade => $"Setup is ready to replace {ProductName} {_state.Version} with the OLDER version {_payload.Version}.",
                    _ => $"Setup is ready to repair {ProductName} {_payload.Version}.",
                },
            "",
            "Game folder:\n" + _target,
        };
        if (_payload.HasVariants)
            lines.Add("\nGame version: " + GameEdition.DisplayName(_edition));

        var page = Page(Para(string.Join("\n", lines)));

        // first install: on; reinstall: keep what the player chose last time
        _autoUpdate ??= _state is null || File.Exists(Path.Combine(_target!, AutoUpdateFile));
        var autoUpdate = new CheckBox { Content = "Check for Seasons updates when The Sims starts", IsChecked = _autoUpdate };
        autoUpdate.IsCheckedChanged += (_, _) => _autoUpdate = autoUpdate.IsChecked == true;
        page.Children.Add(autoUpdate);

        var warnings = new List<string>();
        if (!SimsLocator.LooksLikeSimsFolder(_target!))
            warnings.Add("This folder does not look like a Sims folder (expected Sims.exe and GameData).");
        if (!Directory.Exists(Path.Combine(_target!, "ExpansionPack7")))
            warnings.Add("The Sims: Makin' Magic (ExpansionPack7) was not found. Seasons is meant to be installed on top of the complete game with all expansion packs.");
        // the game itself ends at ExpansionPack7: ExpansionPack8 without a setup record means Seasons was copied in by hand
        if (_state is null && Directory.Exists(Path.Combine(_target!, "ExpansionPack8")))
            warnings.Add(ManualInstallWarning);
        if (VersionUtil.IsPreRelease(_payload.Version))
            warnings.Add($"This is a beta version ({_payload.Version}). There might be bugs.");
        foreach (var w in warnings)
            page.Children.Add(new TextBlock { Text = "Warning: " + w, TextWrapping = TextWrapping.Wrap, Foreground = Brushes.Maroon });

        page.Children.Add(Para($"Click {verb} to begin, or Back to change your choices."));
        // several warnings plus a long game path can be taller than the page: scroll instead of cutting them off
        SetInterior($"Ready to {verb}", "The wizard is ready to begin.", new ScrollViewer
        {
            Content = page,
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
        });
        NextButton.Content = verb;

        var needed = ModInstaller.BytesNeeded(_payload, _state, _edition) + 32L * 1024 * 1024;
        try
        {
            var root = Path.GetPathRoot(Path.GetFullPath(_target!));
            if (root is not null && new DriveInfo(root).AvailableFreeSpace is var free && free < needed)
            {
                SetError($"Not enough disk space: about {needed / (1024 * 1024)} MB is needed, only {free / (1024 * 1024)} MB is free.");
                NextButton.IsEnabled = false;
            }
        }
        catch (Exception) { }
    }

    private void BuildConfirmRemove()
    {
        SetInterior("Remove the Program", $"You have chosen to remove {ProductName} from your game.",
            Page(
                Para($"Setup is ready to remove {ProductName} {_state!.Version} from:\n{_target}"),
                Para("Every file Seasons added will be deleted and the original game files it replaced will be restored. " +
                     "Your saved games are backed up first."),
                Para("Click Remove to continue, or Back to change your choice.")));
        NextButton.Content = "Remove";
    }

    private static Control Option(string title, string detail) => new StackPanel
    {
        Spacing = 1,
        Children =
        {
            new TextBlock { Text = title, FontWeight = FontWeight.Bold, TextTrimming = TextTrimming.CharacterEllipsis },
            new TextBlock { Text = detail, TextWrapping = TextWrapping.Wrap },
        },
    };

    // ---------------------------------------------------------------- progress

    private async Task RunAsync()
    {
        var target = _target!;
        var remove = _remove;
        var verb = remove ? "Remove" : ActionLabel(_action);

        _step = Step.Progress;
        _running = true;
        BackButton.IsEnabled = false;
        NextButton.IsEnabled = false;
        CancelButton.IsEnabled = false;

        var phase = new TextBlock { TextWrapping = TextWrapping.Wrap };
        SetExterior(remove ? $"Removing {ProductName}" : $"Installing {ProductName}", Page(phase));
        ShowCopyBox(true);

        var progress = new Progress<InstallProgress>(p => SetCopyProgress(p.Fraction, ShownPath(target, p.Message)));

        // 1. Saved games backup
        string backupSummary;
        try
        {
            var dir = await Task.Run(() => SaveBackup.Run(target, verb.ToLowerInvariant() + (remove ? "" : " " + _payload.Version), progress, CancellationToken.None));
            backupSummary = dir is null ? "No saved games were found to back up." : "Your saved games were backed up to:\n" + dir;
        }
        catch (Exception ex)
        {
            ShowCopyBox(false);   // ask in the wizard
            phase.Text = "Your saved games could not be backed up:\n" + ErrorText.Describe(ex) + "\n\nContinue WITHOUT a backup?";
            phase.Foreground = Brushes.Red;
            NextButton.Content = "Continue";
            NextButton.IsEnabled = true;
            CancelButton.IsEnabled = true;
            _backupDecisionPending = true;
            _backupDecision = new TaskCompletionSource<bool>();
            var go = await _backupDecision.Task;
            _backupDecisionPending = false;
            NextButton.IsEnabled = false;
            CancelButton.IsEnabled = false;
            if (!go)
            {
                Finish(false, "Setup was cancelled", "Nothing was changed.");
                return;
            }
            backupSummary = "Saved games were NOT backed up.";
            ShowCopyBox(true);
        }

        // 2. Install / uninstall
        SetCopyProgress(0, "");
        Exception? failure = null;
        try
        {
            var payload = _payload;
            var edition = _edition;
            if (remove) await Task.Run(() => ModInstaller.Uninstall(target, progress, CancellationToken.None));
            else await Task.Run(() => ModInstaller.Apply(payload, target, edition, progress, CancellationToken.None));
        }
        catch (Exception ex) { failure = ex; }

        if (failure is null)
            SetAutoUpdate(target, !remove && _autoUpdate == true);

        if (failure is null && remove)
            Finish(true, "Uninstall Complete", $"{ProductName} has been removed and the original game files were restored.\n\n{backupSummary}");
        else if (failure is null)
            Finish(true, "Setup Complete",
                $"{ProductName} {_payload.Version} has been installed.\n\n{backupSummary}\n\n" +
                "Replaced game files were backed up to:\n" + ModInstaller.StateDir(target), offerLaunch: true);
        else
            Finish(false, remove ? "Uninstall Failed" : "Setup Failed", ErrorText.Describe(failure) +
                (failure is UnauthorizedAccessException ? "\n\nTry running setup as administrator." : "") +
                (failure is IOException ? "\n\nIf The Sims or another program is using these files, close it and try again." : "") +
                "\n\nNothing was changed: every file was put back as it was.");
    }

    /// <summary>Creates or deletes the update check opt-in file (best effort: a failure only means no update check).</summary>
    private static void SetAutoUpdate(string target, bool on)
    {
        var path = Path.Combine(target, AutoUpdateFile);
        try
        {
            if (on)
                File.WriteAllText(path, "While this file is here, The Sims: Seasons checks for a newer version when the game starts.\r\n" +
                                        "Delete it (or run Setup again) to turn that off.\r\n");
            else
                File.Delete(path);
        }
        catch (Exception) { }
    }

    /// <summary>Hides the wizard and shows the small copy status box in the corner (or the other way round).</summary>
    private void ShowCopyBox(bool show)
    {
        WizardDialog.IsVisible = !show;
        CopyBox.IsVisible = show;
        if (show) SetCopyProgress(0, "");
        ShowSlides(show);
    }

    /// <summary>Pictures in the middle of the backdrop while copying (installer_assets/install/1.bmp, 2.bmp, ...).</summary>
    private void ShowSlides(bool show)
    {
        if (show && _slides.Count == 0)
        {
            try
            {
                _slides.AddRange(AssetLoader.GetAssets(new Uri(InstallImages), null)
                    .Where(u => u.AbsolutePath.EndsWith(".bmp", StringComparison.OrdinalIgnoreCase) ||
                                u.AbsolutePath.EndsWith(".png", StringComparison.OrdinalIgnoreCase))
                    .OrderBy(u => int.TryParse(Path.GetFileNameWithoutExtension(u.AbsolutePath), out var n) ? n : int.MaxValue)
                    .ThenBy(u => u.AbsolutePath, StringComparer.OrdinalIgnoreCase));
            }
            catch (Exception) { }
        }
        if (show && _slides.Count > 0)
        {
            ShowSlide(0);
            InstallSlide.IsVisible = true;
            _slideshow.Start();
        }
        else
        {
            _slideshow.Stop();
            InstallSlide.IsVisible = false;
            (InstallSlide.Source as IDisposable)?.Dispose();
            InstallSlide.Source = null;
        }
    }

    private void ShowSlide(int index)
    {
        if (_slides.Count == 0) return;
        _slideIndex = index % _slides.Count;
        var old = InstallSlide.Source as IDisposable;
        try { InstallSlide.Source = new Bitmap(AssetLoader.Open(_slides[_slideIndex])); }
        catch (Exception) { return; }
        old?.Dispose();
    }

    private void SetCopyProgress(double fraction, string file)
    {
        var percent = (int)Math.Clamp(fraction * 100, 0, 100);
        CopyFile.Text = FitPath(file, CopyFile.Bounds.Width > 0 ? CopyFile.Bounds.Width : 296);
        CopyPercentDark.Text = CopyPercentLight.Text = percent + "%";
        var width = CopyBar.Bounds.Width > 0 ? CopyBar.Bounds.Width : 292;
        CopyPercentLight.Width = width;          // centred over the whole bar, clipped by the navy fill
        CopyFill.Width = width * percent / 100;
    }

    /// <summary>
    /// Shortens a path that is too wide for the copy box to "C:\Program Files\Maxis\...\" plus as many of its last
    /// characters as fit (same rule as FitPath in the Windows 9x setup).
    /// </summary>
    private string FitPath(string path, double width)
    {
        var typeface = new Typeface(CopyFile.FontFamily, CopyFile.FontStyle, CopyFile.FontWeight);
        bool Fits(string s) => new FormattedText(s, System.Globalization.CultureInfo.CurrentCulture,
            FlowDirection.LeftToRight, typeface, CopyFile.FontSize, null).WidthIncludingTrailingWhitespace <= width;
        if (Fits(path)) return path;

        // keep the drive and the first two folders ("C:\Program Files\Maxis\"), or only the first one, or nothing,
        // whichever still leaves room for the end of the path (its last 16 characters)
        var end = path[Math.Max(0, path.Length - 16)..];
        string head = "...";
        var cut = 0;
        for (var keep = 3; keep >= 2 && head == "..."; keep--)
        {
            var at = 0;
            for (int i = 0, seps = 0; i < path.Length && at == 0; i++)
                if (path[i] is '\\' or '/' && ++seps == keep) at = i + 1;
            if (at > 0 && Fits(path[..at] + "..." + end)) { head = path[..at] + "..."; cut = at; }
        }

        int lo = Math.Max(cut, 1), hi = path.Length - 1;     // first tail start that fits (binary search)
        while (lo < hi)
        {
            var mid = (lo + hi) / 2;
            if (Fits(head + path[mid..])) hi = mid; else lo = mid + 1;
        }
        return head + path[lo..];
    }

    /// <summary>"Copying ExpansionPack8/x.far" becomes the full destination path, as the classic setup showed it.</summary>
    private static string ShownPath(string target, string message)
    {
        foreach (var verb in new[] { "Copying ", "Removing " })
            if (message.StartsWith(verb, StringComparison.Ordinal))
                return Path.Combine(target, message[verb.Length..].Replace('/', Path.DirectorySeparatorChar));
        return message;
    }

    private void Finish(bool success, string title, string text, bool offerLaunch = false)
    {
        ShowCopyBox(false);
        _running = false;
        _slideshow.Stop();
        _step = Step.Finish;
        ShowImage((int)Step.Finish);
        _history.Clear();

        var page = Page(Para(text));
        _launchBox = null;
        if (success && offerLaunch && _target is not null && SimsLocator.FindGameExe(_target) is not null)
        {
            _launchBox = new CheckBox { Content = "Launch The Sims now", IsChecked = true };
            page.Children.Add(_launchBox);
        }
        page.Children.Add(Para("Click Finish to close Setup."));
        SetExterior(title, new ScrollViewer { Content = page, HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled });

        BackButton.IsVisible = false;
        CancelButton.IsVisible = false;
        NextButton.Content = "Finish";
        NextButton.IsEnabled = true;
        NextButton.Focus();
    }

    // ---------------------------------------------------------------- helpers

    private async Task<string?> PickFolderAsync()
    {
        IStorageFolder? start = null;
        if (_target is not null)
            start = await StorageProvider.TryGetFolderFromPathAsync(_target);
        var result = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
        {
            Title = "Choose your The Sims folder (contains Sims.exe)",
            AllowMultiple = false,
            SuggestedStartLocation = start,
        });
        return result.Count > 0 ? result[0].TryGetLocalPath() : null;
    }

    /// <summary>Classic Yes/No message box with a warning icon. TRUE = Yes.</summary>
    private async Task<bool> AskYesNoAsync(string message) =>
        await MessageBox.ShowDialog(this, message, ProductName + " Setup", MessageBoxButtons.YesNo, MessageBoxIcon.Warning)
        == MessageBoxResult.Yes;

    /// <summary>Classic message box with an OK button and a warning icon.</summary>
    private Task ShowMessageAsync(string message) =>
        MessageBox.ShowDialog(this, message, ProductName + " Setup", MessageBoxButtons.Ok, MessageBoxIcon.Warning);

    private static InstallState? SafeReadState(string dir)
    {
        try { return ModInstaller.ReadState(dir); }
        catch (Exception) { return null; }
    }

    internal static string ActionLabel(InstallAction action) => action switch
    {
        InstallAction.Upgrade => "Upgrade",
        InstallAction.Reinstall => "Reinstall",
        InstallAction.Downgrade => "Downgrade",
        _ => "Install",
    };

    public async Task SaveScreenshotAsync(string path)
    {
        await Task.Delay(500);
        var size = new PixelSize((int)Bounds.Width, (int)Bounds.Height);
        using var bitmap = new RenderTargetBitmap(size);
        bitmap.Render((Visual)Content!);
        using var file = File.Create(path);
        bitmap.Save(file);
    }
}
