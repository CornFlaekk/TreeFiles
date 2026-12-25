# TreeFiles

![TreeFiles demonstration](media/treef-demo.gif)

TreeFiles is a CLI tool for easy directory space allocation visualization.

The same C++17 sources support native Windows and Linux. Windows uses PDCurses
and the system's default file associations; Linux uses ncurses and `xdg-open`.

## Download and run

The [GitHub releases page](https://github.com/CornFlaekk/TreeFiles/releases) hosts
Windows x64 and Linux x64 packages for each published version. Download the
package for your platform and its `.sha256` file. Packages include the executable,
this guide, the demonstration and third-party notices.

On Windows, extract `treefiles-windows-x64.zip` and run from PowerShell:

~~~powershell
Get-FileHash .\treefiles-windows-x64.zip -Algorithm SHA256
Expand-Archive .\treefiles-windows-x64.zip -DestinationPath .\TreeFiles
.\TreeFiles\treefiles.exe "$env:USERPROFILE\Documents"
~~~

Compare the SHA-256 result with `treefiles-windows-x64.zip.sha256`. The executable
requires no compiler, WSL or extra runtime DLLs. Add its directory to your own
PATH if you want to run `treefiles.exe` from any folder.

On Debian/Ubuntu, install the runtime libraries, verify the archive and extract it:

~~~bash
sudo apt-get install libncursesw6 libstdc++6 xdg-utils
sha256sum --check treefiles-linux-x64.tar.gz.sha256
mkdir -p TreeFiles
tar -xzf treefiles-linux-x64.tar.gz -C TreeFiles
./TreeFiles/treefiles ~/Documents
~~~

The Linux package requires glibc 2.35 or newer. For an older distribution or
another architecture, build from source using the instructions below.

## Windows development (PowerShell)

Clone the repository and run:

```powershell
cd TreeFiles
.\scripts\build_windows.ps1 -Test
.\build\windows-debug\treefiles.exe .
```

The first build downloads a pinned, SHA-256-verified [w64devkit](https://github.com/skeeto/w64devkit)
toolchain into `.tools/` and PDCurses 3.9 into the CMake build directory. It
requires internet access. Later builds reuse these downloads. No administrator
access or global PATH changes are required. WSL and the old MinGW compiler are
not needed. Use a PowerShell terminal in Windows Terminal or VS Code.

If Windows PowerShell blocks local scripts, allow them for the current session:

```powershell
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass
```

To use the compiler, CMake and GDB directly in the current PowerShell session:

```powershell
.\scripts\setup_windows.ps1
cmake --build build/windows-debug
ctest --test-dir build/windows-debug --output-on-failure
gdb .\build\windows-debug\treefiles.exe
```

For a release build and a distributable ZIP:

```powershell
.\scripts\build_windows.ps1 -Configuration Release -Test
.\scripts\package_windows.ps1
```

The Windows executable statically links PDCurses and the C++ runtime. Users can
extract the ZIP and run `treefiles.exe` without installing the development tools.

After a Release build, double-click `TreeFiles.bat` to choose a folder or drive in
a maximized Windows Terminal, or drop a folder or drive on it. Its interface is in
Spanish.

## Linux development

On Debian/Ubuntu:

```bash
sudo apt-get update
sudo apt-get install -y g++ cmake ninja-build libncurses-dev xdg-utils
cmake -S . -B build/linux-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/linux-debug --parallel
ctest --test-dir build/linux-debug --output-on-failure
./build/linux-debug/treefiles .
```

The existing `make`, `make test` and `make install` commands also remain supported.
The Makefile is for Linux; use CMake or the PowerShell scripts on Windows.

## Usage

~~~text
treefiles [--headless] [--page-size N] [--lang en|es] [--save-settings] [--sort size|name|mtime] [--order asc|desc] [--filter TEXT] [--ext EXT] [directory]
treefiles --export json [--output FILE] [options] directory
treefiles --export csv --output FILE [options] directory
~~~

Without a directory, the interactive interface first asks where to look: your user
folder, the current folder or a drive, with the space left on each one. Headless
mode uses the current folder.

| Option | Behavior |
|--------|----------|
| `directory` | Directory to inspect; defaults to the current directory |
| `--page-size N` / `--page-size=N` | Files and directories per page; default 1000 on screen and 30 in headless mode |
| `--lang en` / `--lang es` | Interface language; English is the default |
| `--sort KEY` | Sort by `size`, `name`, or `mtime`; default `size` |
| `--order DIR` | Sort `asc` or `desc`; default `desc` |
| `--filter TEXT` | Keep files and links whose filename contains `TEXT` |
| `--ext EXT` | Keep files and links with this final extension, with or without a leading dot |
| `--export json` | Export all direct children as a versioned JSON report; defaults to stdout |
| `--export csv --output FILE` | Export all direct children as UTF-8 CSV, replacing the output atomically |
| `--output FILE` | Optional JSON destination; with CSV, the output file is required |
| `--save-settings` | Save the effective language and page size for future runs |
| `--headless` | Read events from stdin and print structured frames |
| `--help`, `-h` | Show command-line help |
| `--version` | Show the application version |

Pass a directory as the optional argument; the default is the current directory.
Quote paths containing spaces. Use the arrows to select, `E` to expand/collapse,
`N`/`P` for pagination, Space to open, Delete to delete after confirmation,
`B` to change colors, and `Q` to quit.

```powershell
.\build\windows-debug\treefiles.exe "$env:USERPROFILE\Documents"
'DOWN', 'e', 'q' | .\build\windows-debug\treefiles.exe --headless .
```

Headless mode logs opening actions without launching external applications.
Confirmed deletion in headless mode is permanent and does not use the Recycle Bin.

Use `--page-size N` (or `--page-size=N`) to configure the number of files and
directories per page. The default is 1000 on screen, where the list
scrolls, and 30 in headless mode, unless a different saved page size is present;
`N` must be a positive integer up to
2147483647. The limit applies independently to every directory, including
expanded subdirectories. Previous/next navigation rows do not count toward it.
This option works in both interactive and headless mode. Use `--help` for usage.

Settings are loaded from the same `config.ini` as bar colors. Defaults are
English and 30 entries per page (1000 on screen). A valid config value overrides the default;
`--lang` and `--page-size` override config for the current session. They are
saved only when you pass `--save-settings`, for example:

~~~powershell
.\build\windows-debug\treefiles.exe --lang es --page-size 10 --save-settings .
~~~

Changing bar colors keeps the saved language and page size. Existing config
files with only foreground/background continue to work.

```powershell
.\build\windows-debug\treefiles.exe --page-size 10 .
'n', 'p', 'q' | .\build\windows-debug\treefiles.exe --headless --page-size 10 .
```

```bash
./build/linux-debug/treefiles --page-size 10 .
```

Entries default to size descending, with ties sorted by name ascending. Use
`--sort` and `--order` to choose another order. Name comparisons use UTF-8 byte
order and do not depend on the current locale. Equal sizes or modification
times use the name and then path as stable tie-breakers. Entries without a
readable modification time appear after entries with a time in either
direction, and `W` shows the scan diagnostic.

Press `S` to cycle size, name, and modification time, and `T` to switch between
ascending and descending. Changing the order starts at the first page and
selects the first item. Sorting is applied to all real entries before
pagination, including separately inside expanded directories. Expanding a
folder shows its children in the tree. The size bar and the percentage are relative
to the folder that contains the entry. Wide terminals also show the modification
date and how many files each folder contains. Pagination and scrolling are independent: a large page
can still be scrolled to fit the terminal.

Use `--filter TEXT` and `--ext EXT` together to narrow the listing. Filename
substring and final-extension comparisons ignore ASCII letter case; non-ASCII
UTF-8 bytes are compared exactly, without Unicode case folding or normalization.
The extension is the final extension only, and may be written as `txt` or
`.txt`. Filters apply to files and links in the root and expanded directories;
directories remain visible as context. Filtering happens before pagination,
does not expand folders automatically, and does not change directory size
totals.

Searching with `/` in the interactive interface covers every subfolder and lists the
matching files and folders with their location. With an extension, only files match.
On Windows this search also ignores accents.
`A` lists every file of the tree in the same way, largest first unless you change
the order. Percentages there are relative to the whole tree. Links are not included.
Backspace or Escape returns to the folders.

### Measured sizes

Folders already measured in a session are remembered, so moving around only reads
what is missing. Deleting an item measures its parents again. Changes made by other
programs inside a measured folder appear after pressing `R`.

### Exporting reports

Export mode does not start curses, read settings or save preferences. It reports
every direct child of the root, regardless of `--page-size`; directory entries
include their aggregate logical byte size, but their children are not rows.
Sorting and filters use the same rules as the interactive and headless views.
JSON always uses stable English schema keys and canonical `file`, `directory`
and `link` type names, regardless of `--lang`.

~~~powershell
.\build\windows-debug\treefiles.exe --export json --sort name --order asc "$env:USERPROFILE\Documents"
.\build\windows-debug\treefiles.exe --export csv --output .\report.csv --ext txt .
$report = Get-Content .\report.json -Raw -Encoding UTF8 | ConvertFrom-Json
~~~

~~~bash
./build/linux-debug/treefiles --export=json --filter report --ext=.txt "$HOME/Documents" > report.json
./build/linux-debug/treefiles --export csv --output report.csv .
~~~

The JSON v1 object contains `schema_version`, absolute UTF-8 `root`, `complete`,
the selected `sort` and `filter`, an `entries` array and `diagnostics`. Each row
has a slash-separated path relative to the root, canonical type, byte-accurate
`size_bytes` (null when unavailable), depth and `size_status`. CSV has the fixed
header `root,path,type,size_bytes,depth,size_status,scan_complete`; an unknown
size is an empty field. CSV diagnostics go to stderr; JSON includes them in the
report and also writes readable diagnostics to stderr. Output files are written
to a temporary sibling and replace the destination only after the full report
is written successfully.

Exit status is 0 for a complete report, 1 when the root cannot be scanned or
the output cannot be opened/written, 2 for invalid CLI combinations or values,
and 3 when a valid partial report was produced. A partial report retains readable rows and marks
`complete`/`scan_complete` false. A missing root produces a diagnostic JSON
object on stdout when JSON targets stdout; a failed scan never replaces an
existing output file.

Displayed sizes are logical file lengths in bytes, including sparse files; they
do not estimate how many storage blocks a file occupies. Files larger than 1 TiB
are included in directory totals.

### Keyboard shortcuts

| Key | Action |
|-----|--------|
| Up / `k` | Move up |
| Down / `j` | Move down |
| Right / `l` | Expand a directory; advance a selected next-page row |
| Left / `h` | Fold a directory; from a child, select and fold its parent |
| Enter | Enter the selected directory, open the selected file, or activate a page row |
| Backspace | Return to the parent directory, to the drives from the top of one, or from a file list to the folders |
| `D` | Choose a drive, your user folder or the current one |
| `A` | List the largest files of the whole tree, or return to the folders |
| `M` or Insert | Mark or unmark the selected item; Delete then applies to every marked item |
| Tab | Open the options menu of the selected item |
| `O` | Go to another path, relative to the current root or absolute; suggests folders while you type |
| Page Up / Page Down | Move one screen up or down |
| `g` or Home / `G` or End | Select the first / last row of the current tree |
| `E` | Toggle directory expansion or activate a pagination row |
| `N` / `P` | Next / previous page of the selected directory |
| `R` | Measure everything again |
| Escape | Cancel the active scan and keep the last completed listing; otherwise unmark everything, or return to the folders |
| `S` | Cycle size, name, and modification-time sorting |
| `T` | Toggle ascending or descending order |
| `/` | Search the whole tree by name and extension; Tab changes fields, Enter applies, Escape cancels |
| `F` | Clear the search |
| Space | Open with the system's default application |
| Delete | Move the selected or marked items to the Recycle Bin after confirmation (Linux: delete them permanently) |
| `B` | Choose the bar's background and text colors, previewed as you move or hover; Escape restores them |
| `W` | Review filesystem errors and omitted entries from the last scan |
| `?` | Show every shortcut; press a key or click an entry to use it |
| `Q` | Quit |

Scans run in a managed background worker. While one is active, TreeFiles shows
the scan root, directories and entries processed, bytes counted and elapsed
time. It keeps the previous completed listing available for selection and
scrolling; Delete is disabled until the replacement completes. Press Escape to
cancel. Pressing `R` or changing roots replaces the pending scan with the
latest request. Cancellation is cooperative between filesystem operations, so
a filesystem call already blocked by the operating system must return first.
All terminal drawing and key handling stay on the main thread.

TreeFiles lists symbolic links and Windows directory junctions without following
them. A link can be opened with Space or deleted without deleting its target.
If an item could not be read, directory sizes are marked partial or unavailable;
press `W` to review the affected paths and filesystem errors.

In the color picker, use arrows or `j/k`, Enter to confirm each color and Escape
to cancel. The picker starts with the current colors. In delete confirmations,
use left/right or `h/l` to select, Enter to confirm, or `y/n` to answer directly.
"No" is selected at first and Escape cancels. Marks are kept while you search or sort
and cleared when you open another folder. On Windows, an item that the Recycle Bin
cannot take, for example on a network drive, is only deleted permanently after a
second confirmation. Recycled items free disk space once the Recycle Bin is emptied.

While you type a path, suggestions come from the folder being typed. Until the
first separator they also include drives and the folders in your home directory.
Tab completes the first or highlighted one and lists what is inside, Up and Down
highlight, and Enter or a click goes there. If the typed text is not a folder,
Enter goes to the first suggestion.

### Mouse

The mouse works alongside the keyboard:

| Action | Result |
| --- | --- |
| Click a row | Select it |
| Click a directory's `▸`/`▾` marker | Expand or collapse it |
| Double-click a row | Enter the directory or open the file |
| Ctrl+click a row | Mark or unmark it |
| Right-click a row | Open, show in the file manager, copy the path, mark or delete |
| Click a next/previous-page row | Change page |
| Wheel | Scroll the list or the warnings |
| Click or drag the scrollbar | Jump to that position |
| Click a footer button | Same as pressing its key |
| Click the path, filter or sort order in the header | Change it |

The footer shows what applies to the selected row; `?` lists everything else.
Popup options, colors and hints can be clicked too. Hold `Shift` while dragging
to select terminal text.

### Language

English is the default. Select Spanish for a session with:

~~~powershell
.\build\windows-debug\treefiles.exe --lang es --page-size 10 .
~~~

`--lang=es` also works. The language covers the footer, page labels, prompts,
color picker, scan status and command-line help. Headless protocol keys
such as `selected_index` remain stable; the `language` field identifies the
selected language. Unsupported language codes exit with code 2.

### Saved colors

Confirm both colors with `B` to save them automatically for the next session.
Canceling the picker keeps the current configuration. Settings are per user:

| Platform | Configuration file |
|----------|--------------------|
| Windows | `%LOCALAPPDATA%\TreeFiles\config.ini` |
| Linux | `$XDG_CONFIG_HOME/treefiles/config.ini`, or `~/.config/treefiles/config.ini` |

The file uses canonical English color names:

~~~ini
foreground=black
background=yellow
~~~

Supported names are `black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`
and `white`. Missing or invalid fields use their defaults. Remove the file to
reset the colors. Saving uses a temporary file and replaces the old file only
after the write succeeds; a failed save reports an error.

Set `TREEFILES_CONFIG` to a different file for portable use or isolated tests:

~~~powershell
$env:TREEFILES_CONFIG = "$PWD\colors.ini"
.\build\windows-debug\treefiles.exe .
~~~

### Headless use and tests

Pipe one event per line. Arrow events use `UP`, `DOWN`, `LEFT` and `RIGHT`;
`SPACE`, `DELETE`, `ENTER`, `BACKSPACE` and `REFRESH` represent those actions.
`CD <path>` changes to a path relative to the current root or to an absolute
path; the entire remainder of the line is treated as the literal path. Letter shortcuts work as
in the interactive interface. `COLOR foreground background` applies and saves
colors; `SORT <key> <order>` changes sorting with canonical values such as
`SORT mtime asc`; `FILTER <text>` sets the filename substring to the complete
remainder of the line; `EXT <extension>` sets the final-extension filter;
`CLEAR_FILTER` clears both. `FILTER` and `EXT` combine with the other active
filter and reset pagination, selection, and scrolling. `B` only logs the
available choices in headless mode. Headless scans remain synchronous by
default. `SCAN_START` starts an asynchronous scan, `CANCEL_SCAN` requests
cancellation, and `WAIT_SCAN` waits for the active and replacement scans to
finish. While a scan runs, frames retain the last completed listing and report
the target and progress counters.

~~~powershell
'COLOR white blue', 'j', 'l', 'q' |
    .\build\windows-debug\treefiles.exe --headless --page-size 10 .
~~~

Frames contain the current path, language, page size, `sort_key`/`sort_order`,
`filter_text`, `filter_extension`, and `matching_files`, as well as pagination,
selection, scrolling, expansion, colors, entry list, `scan_status`, and structured
`diagnostics_count`/`diagnostic_N` records. They also include
`async_scan_state`, `async_scan_root`, `scan_progress_entries`,
`scan_progress_directories`, `scan_progress_bytes`, and
`scan_progress_elapsed_seconds`. Headless opening logs an action;
confirmed deletion removes files permanently. Exit codes are 0 on success, 1 when the
root cannot be listed, and 2 for invalid command-line options. Errors isolated
to a child keep accessible results and mark the scan partial.

## Troubleshooting

- If Windows blocks local scripts, use the process-scoped execution policy
  shown above. Run the build from PowerShell in Windows Terminal or VS Code.
- If the first Windows build cannot download dependencies, check internet
  access and rerun it. Downloads are checksum-verified and cached in `.tools/`.
- If a Linux package reports a missing ncurses library, install `libncursesw6`.
  A glibc version error requires building from source on your distribution.
- If file opening fails on Linux, install `xdg-utils` and run within a desktop
  session. Windows uses the registered file association.
- If colors cannot be saved, check that the configuration directory is writable
  or set `TREEFILES_CONFIG` to a writable file.

## Releases

GitHub Actions builds and tests Windows x64 and Linux x64 on pushes and pull
requests. Publishing a GitHub release triggers builds of that release's tag.
After **both** platforms pass, the workflow attaches:

- `treefiles-windows-x64.zip`
- `treefiles-linux-x64.tar.gz`
- A SHA-256 checksum file for each package.

The workflow must be present in the release's tagged commit. A failed build
prevents the upload job; rerun the failed workflow after resolving the problem.

For a new version, update `include/version.h` and the version checked by both
`scripts/test_scenarios` files, merge that change and wait for both platform checks
on `main`. Then publish a release whose tag matches, such as `v0.2.0`. Publishing
triggers the release workflow, which verifies the package checksums and attaches
both platforms. Downloadable archives are also available as workflow artifacts
before publication.
The Linux package is built on Ubuntu 22.04 and needs glibc 2.35 or newer and
the ncurses wide-character and C++ runtimes (`libncursesw6` and `libstdc++6`
on Ubuntu 22.04 or newer).
Both platforms include third-party notices in `licenses/`.
