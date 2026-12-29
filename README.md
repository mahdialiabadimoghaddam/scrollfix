# scrollfix

[![Build](https://github.com/mahdialiabadimoghaddam/scrollfix/actions/workflows/build.yml/badge.svg)](https://github.com/mahdialiabadimoghaddam/scrollfix/actions/workflows/build.yml)

A small Windows tool that fixes a jumpy mouse wheel. A worn scroll encoder sometimes reports ticks in the wrong direction, so the page bounces while you scroll. `scrollfix` detects those ticks and corrects them before applications see them.

## Download

**[Download scrollfix.exe — latest stable release](https://github.com/mahdialiabadimoghaddam/scrollfix/releases/latest/download/scrollfix.exe)**

Download the executable, move it to a folder where you want to keep it (such as `Documents`), and double-click it. No installation or programming tools are required.

**Need a build of the latest commit?** Open [GitHub Actions](https://github.com/mahdialiabadimoghaddam/scrollfix/actions/workflows/build.yml), select the latest successful **Build scrollfix** run, and download the `scrollfix-windows-x64` artifact. Extract `scrollfix.exe` from the ZIP. Development artifacts are temporary and expire after 30 days; use the Releases link above for stable versions.

If Windows shows a blue "Windows protected your PC" message, click **More info**, then **Run anyway**. This appears because the program is not digitally signed. Only do this if you downloaded it from this repository.

## How it works

The program installs a low-level mouse hook (`WH_MOUSE_LL`) and keeps a running score of recent wheel ticks:

- Each tick adds to the score (positive for up, negative for down).
- Older ticks fade out exponentially.
- The scroll direction changes only when opposite ticks outweigh recent history.
- A tick against the current direction is blocked and re-sent in the current direction.
- After a pause, the next tick starts a new gesture.

Events injected by software, and partial ticks (common with touchpads), pass through unchanged.

## Results

Measured by replaying one recording from one faulty mouse through the filter:

| Recording phase | Wrong ticks without filter | With filter |
|---|---|---|
| Scrolling down only | 20% | 1.5% |
| Scrolling up only | 18% | 2.7% |
| Normal use (estimated) | ~18% | ~6% |

The parameters were tuned on this same recording, so results on other mice will differ.

## Everyday use

The program starts hidden in the tray (the icons near the clock) and shows a short notification. Click the icon to open its window. Windows may keep new icons behind the small `^` arrow.

### Is it running?

Look for its icon in the tray, near the clock. If you do not see it, click the small `^` arrow. Click the icon to open the window.

### How do I stop it?

Close the window with **X**, or right-click the tray icon and choose **Exit**. You can also press `Ctrl`, `Alt` and `Q` together.

### How do I make it start automatically?

Open the window from the tray icon and press `1`. Press `1` again to turn this off. If you move the program to another folder, turn it off and on again.

### It does not work in some programs

Programs running "as administrator" ignore the filter unless it also runs as administrator. To do that, stop it, then right-click `scrollfix.exe` and choose **Run as administrator**. The startup shortcut above does not do this.

## Automated builds and releases

GitHub Actions builds `scrollfix.exe` on Windows for every push and pull request to `main`, and on manual runs. Each successful run publishes a `scrollfix-windows-x64` artifact that is retained for 30 days.

Stable releases include `scrollfix.exe` as a direct download. To publish one, open **Actions → Build scrollfix → Run workflow**, enter a version tag such as `v1.0.0` in the **release_tag** field, and run it. The workflow creates the version tag and GitHub release. Pushing a `v*` tag directly also builds and publishes a release.

## Building it yourself (optional)

**Skip this section if you downloaded the ready-made program.** It is only for people who want to compile the code themselves, for example to check or change it. For this you need a free tool called a compiler (MinGW-w64).

1. Right-click the Start button, open **Terminal**, and install the compiler:

   ```powershell
   winget install -e --id BrechtSanders.WinLibs.POSIX.UCRT
   ```

2. Close Terminal and open it again.
3. Download `scrollfix.c` from this repository, then go to the folder that contains it. For the Downloads folder:

   ```powershell
   cd $HOME\Downloads
   ```

4. Build the program:

   ```powershell
   gcc scrollfix.c -O2 -mwindows -o scrollfix.exe -luser32 -lgdi32 -lshell32 -lole32 -luuid -lm
   ```

The new `scrollfix.exe` appears in the same folder.

## Changing the settings

The first time you run `scrollfix.exe`, it creates a file called `scrollfix.ini` in the same folder. You can change how the tool behaves by editing it. No programming or building is needed.

1. Open `scrollfix.ini` with Notepad.
2. Change a number and save the file.
3. Stop the tool (close its window or use **Exit** in the tray) and start it again.

| Setting | Default | What it does |
|---|---|---|
| `tau_ms` | 1500 | How long old scrolling is remembered, in milliseconds (1 to 60000) |
| `flip_at` | 1 | Higher values make it harder to change direction (0 to 100, less than `cap`) |
| `cap` | 5 | Lower values make direction changes quicker but remove less noise (1 to 100) |
| `idle_ms` | 600 | Pause in milliseconds after which scrolling starts fresh (0 to 60000) |

`replace_noise` (default 0) chooses what happens to a noise tick: `1` replaces it with a correct tick, `0` ignores it.

**If direction changes feel slow**, try `cap = 3`. **To restore the defaults**, delete `scrollfix.ini` and start the tool again.

## Limitations

- A real change of direction can be delayed by a few ticks.
- The filter applies to every mouse, including healthy ones.
- Applications that read Raw Input, such as many games, may still see the noise.
- Antivirus software or SmartScreen may warn about unsigned programs that use mouse hooks.
- This is a software workaround. Replacing the scroll encoder or the mouse is the lasting fix.

## Attribution

The code for this project was written with Sonnet 5.6.
