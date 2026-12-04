# NppMarkdownNext (Kelk Reader Edition)

NppMarkdownNext is an ultra-lightweight native Markdown reader and live preview plugin for Notepad++, built on the core rendering engine of [Kelk](https://github.com/mohsen-1984/kelk). It embeds Microsoft Edge WebView2 (Chromium) to provide instant, high-performance rendering for GitHub Flavored Markdown (GFM) with first-class right-to-left (Persian, Arabic, Urdu, Hebrew) bidirectional support, syntax highlighting, and seamless Scintilla synchronization—with zero bloat.

## Key Features

- **Self-Contained Reader**: Bundled HTML, CSS, and JavaScript with no frontend package installation or CDN dependency.
- **Kelk BiDiCore & BidiView**: Flawless Persian, Arabic, Urdu, and Hebrew bidirectional layout with Unicode script classification, character normalization, and isolated code blocks.
- **GFM & Extensions**:
  - Headings, blockquotes, callout alerts (`[!NOTE]`, `[!TIP]`, `[!WARNING]`, `[!هشدار]`, `[!ВАЖНО]`, `[!ВНИМАНИЕ]` …).
  - GFM Tables with column alignment. A table wider than the reading column stays in it and scrolls sideways (a fade marks the hidden side; Shift+wheel or, after Tab, the arrow keys pan it); its **Full width** button or right-click menu spreads it over the whole pane instead, and *Settings → Typography → Wide tables* makes that the default. Drag a header cell's right edge to resize a column (double-click resets). Column widths and each table's width choice are remembered per file across restarts.
  - Footnotes (`text[^1]` … `[^1]: note`).
  - Interactive Task Lists (`- [ ]`, `- [x]`) that synchronize directly with the Notepad++ editor buffer (your selection stays where it was).
  - Images with paths relative to the document's folder, served by the plugin from that folder only: nothing above it, no links or junctions, no device names, up to 8 MB each. Links to other local files open in Notepad++ (documents and images in their default app).
  - Formulas and Mermaid diagrams are shown as their source text.
- **Real-Time Caret & Editor Synchronization**: Moving the editor caret scrolls the reader to the matching line. Double-clicking any element in the preview jumps the editor caret straight to the source line.
- **Preview Themes & Settings**: The animated gear menu provides Follow Notepad++, Light, Dark, Sepia, Monokai, Dracula, Solarized, Nord, GitHub, VS Code Dark, and all 64 Bearded variants, including hover previews. It also controls caret sync, outline, BiDi, auto-show, zoom, HTML copy/export, dark mode, and the language of the plugin's own text (English or Russian; by default the language Notepad++ is shown in). Open it from the preview or **Plugins > NppMarkdownNext > Settings...**. Existing settings are preserved.
- **Zero Network Dependencies**: 100% offline, private, and secure. Zero external font downloads or CDN tracking requests.
- **Export & Clipboard**: 1-click "Save As HTML" (named after the document, with a contents list for longer documents) and "Copy Rendered HTML" to clipboard.
- **Reader tools**: right-click menu (copy, copy link, copy code, copy table as HTML + tab-separated text, table width, select all, find, print / save as PDF, outline), a copy button on code blocks and an outline button next to the settings button. Printing fits wide tables to the page (smaller type, text cells wrap, numbers stay whole).
- **Light when hidden**: a hidden panel's WebView2 drops to its low-memory level at once and is closed after 10 minutes hidden; showing the panel starts it again, with the document, column widths, table widths and reading place restored (row filters and scroll offsets inside tables are not kept).

HTML saves use a temporary sibling file and preserve a recoverable original if replacement fails. Clipboard copy publishes HTML and Unicode text; the menu reports the native result, including partial copy and cancellation. Export uses what the reader shows, with pictures of the document's folder embedded; the native Markdown parser is only the fallback when the reader is not available, and its output can differ for complex Markdown.

## Requirements

- **Operating System**: Windows 10, Windows 11, or Windows Server 2019+ (x64, x86, or ARM64).
- **Host Editor**: Notepad++ 8.x or later.
- **Runtime**: Microsoft Edge WebView2 Runtime (pre-installed on Windows 10/11).

## Installation

### Pre-built Binaries

1. Download the archive matching your Notepad++ architecture from [Releases](https://github.com/theneet0/NppMarkdownNext/releases):
   - `NppMarkdownNext-<version>-x64.zip` for 64-bit Notepad++
   - `NppMarkdownNext-<version>-x86.zip` for 32-bit Notepad++
   - `NppMarkdownNext-<version>-arm64.zip` for ARM64 Notepad++
2. Create a folder named `NppMarkdownNext` inside your Notepad++ `plugins` directory:
   - 64-bit: `C:\Program Files\Notepad++\plugins\NppMarkdownNext\`
   - 32-bit: `C:\Program Files (x86)\Notepad++\plugins\NppMarkdownNext\`
3. Extract `NppMarkdownNext.dll` and `WebView2Loader.dll` into that folder:
   ```text
   Notepad++\plugins\NppMarkdownNext\
       ├── NppMarkdownNext.dll
       └── WebView2Loader.dll
   ```
4. Restart Notepad++. Toggle the preview panel via **Plugins > NppMarkdownNext > Toggle Markdown Preview** or press `Ctrl+Shift+M`.

Release archives contain both DLLs at the ZIP root, plus documentation, theme notices, and `manifest.json`. The manifest records the architecture, source commit/digest, and file hashes. Hashes detect corruption; they do not authenticate the publisher.

### Optional Local Installer

The optional `tools/Install-NppMarkdownNext.ps1` script requires an explicit `-PackagePath`. From the repository root:

```powershell
.\tools\Install-NppMarkdownNext.ps1 -PackagePath .\Release\NppMarkdownNext-1.6.0-x64.zip -DryRun
.\tools\Install-NppMarkdownNext.ps1 -PackagePath .\Release\NppMarkdownNext-1.6.0-x64.zip
```

`-NppDirectory` selects a portable or alternate installation. `-DryRun` validates and displays the selected package without elevation, closing windows, or writing files. `-Force` skips the close confirmation but still requests graceful shutdown and waits for save dialogs; it never kills the editor. Only processes belonging to the selected executable are closed. A Notepad++ of that installation without an open window (hidden in the tray, or left running after an earlier close) is reported by process id instead of being waited for; a normal exit gets up to a minute. `Get-Help .\tools\Install-NppMarkdownNext.ps1 -Full` shows every option.

A successful installation prints its backup directory. Restore it with `-RollbackPath <backup-directory>` and the same `-NppDirectory`. Failed partial installations attempt rollback and retain a recovery directory if restoration also fails. User INI settings are not replaced.

## Keyboard Shortcuts

| Shortcut | Context | Action |
| :--- | :--- | :--- |
| `Ctrl+Shift+M` | Notepad++ | Toggle Markdown Preview dock panel |
| `Ctrl + +` / `+` | Preview panel | Zoom in |
| `Ctrl + -` / `-` | Preview panel | Zoom out |
| `Ctrl + 0` | Preview panel | Reset zoom level to 100% |
| `Ctrl + Wheel` | Preview panel | Zoom in / out |
| `Ctrl + F` | Preview panel | Open Edge's find bar (prefilled with the selected text) |
| `Ctrl + P` | Preview panel | Print or save as PDF |
| `Shift + Wheel` | Wide table | Scroll the table sideways |
| `Tab`, then `←` / `→` | Wide table | Focus a table that scrolls sideways, then pan it |
| `Escape` | Preview panel | Close the context menu, find bar or Table of Contents drawer |
| `Double-Click` | Preview panel | Jump to source line in Notepad++ |

## Configuration

Settings are stored in `NppMarkdownNext.ini` located in the Notepad++ plugin configuration directory (`%APPDATA%\Notepad++\plugins\config\NppMarkdownNext.ini`).

```ini
[Settings]
; 1 = panel opened on startup, 0 = closed
IsPanelVisible=1

; 1 = preview scrolls with editor cursor, 0 = independent scrolling
SyncWithCaret=1

; 1 = show Table of Contents sidebar, 0 = hidden
ShowOutline=0

; 1 = detect RTL/LTR direction dynamically, 0 = LTR default
IsSmartBiDiEnabled=1

; -1 = follow Notepad++ theme, 0 = force Light mode, 1 = force Dark mode
DarkModeOverride=-1

; Zoom factor percentage (30 to 300)
ZoomLevelPercent=100

; Language of the plugin's menus and messages: auto (as Notepad++), en or ru
ReaderLanguage=auto

; Tables wider than the text column: 0 = fit the column and scroll sideways, 1 = use the whole pane
WideTables=0

; Comma-separated list of file extensions that trigger auto-render
SupportedExtensions=.md,.markdown,.mdown,.mkd,.rst
```

Only settings changed in this Notepad++ window are written, so two open instances do not overwrite each other's choices. Per-document reader state (resized table columns, each table's width choice, the reading place) is kept separately in `NppMarkdownNext.documents.ini` in the same folder (one line per document, keyed by a hash of its path; it follows a renamed or saved-as document). A state the file refuses is tried again later and at shutdown.

For troubleshooting, the plugin logs to `%TEMP%\NppMarkdownNext.log` (dated lines, no document content). It records the Notepad++ process id at start and the start and end of its shutdown (`Cleanup: start` / `Cleanup: done`), so a Notepad++ left running without a window shows whether it stopped inside the plugin.

## Architecture

NppMarkdownNext is written in native C++ using the standard Win32 API and Scintilla notification callbacks:

- **Scintilla Notification Loop**: Hooks `SCN_MODIFIED` and `SCN_UPDATEUI` to observe buffer edits. One render timer coalesces text changes with a 50 ms delay; lifecycle refreshes use a forced 1 ms request. Scintilla position fields match the pointer-sized notification ABI. Micro-caret movements that stay on the same line are filtered out before sending IPC messages.
- **AST Parser (`MarkdownParser`)**: Single-pass recursive tokenization into structured blocks (headers, lists, tables, blockquotes, code blocks, alerts, horizontal rules). The inline tokenizer handles bold/italic boundary markers, intra-word snake_case protection (e.g. `foo_bar_baz`), multi-backtick spans, and pipe escaping in table cells.
- **BiDi Processing (`BiDiEngine`)**: Analyzes text direction based on the first strong directional character, isolates directional text in code lines with `<bdi>` and directional CSS markers, and normalizes Arabic Yeh/Kaf characters to Persian equivalents.
- **WebView2 Viewer (`WebView2Viewer`)**: Hosts `ICoreWebView2Controller` and `ICoreWebView2`. Uses JSON messaging for renders and settings. Checkbox changes carry a buffer ID, render revision, source line, marker column, and expected state; the native host verifies the current source snapshot before editing. Pictures of the document's folder are requested as `https://npp-reader-document.local/<folder token>/<path>` and answered by the host (`WebResourceRequested`, registered before the first navigation): the file is read on the thread pool with the rules of `HtmlExporter::ReadDocumentImage`, which the HTML export shares.
- **Kelk Core Bundle (`KelkBundle.inc`)**: Bundled Marked.js, DOMPurify, Highlight.js, and Kelk's BiDiCore/BidiView direction engine. Shared theme, heading, and callout data generate the native and JavaScript views of those contracts.

## Building from Source

### Prerequisites

- Windows 10/11 or Windows Server.
- [LLVM](https://llvm.org/) (`clang++` on your `PATH`, or the default install location `C:\Program Files\LLVM\bin`), or [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw). `windres` is optional — the build script falls back to `llvm-rc` automatically.
- PowerShell 5.1 or PowerShell 7.
- Python 3.10+ for checking the generated theme catalog, and Git for source provenance.

### Build Instructions

1. Clone the repository:
   ```powershell
   git clone https://github.com/theneet0/NppMarkdownNext.git
   cd NppMarkdownNext
   ```

2. Run the build script:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\build.ps1
   ```
   The build script will:
   - Restore the Microsoft.Web.WebView2 NuGet package if not cached locally.
   - Compile and execute the native test suites (`tests/test_suite.cpp`, `test_export_io.cpp`, `test_viewer_lifecycle.cpp`). A rebuild of a source tree that already passed them with the same compiler and WebView2 SDK skips them (the key is in `bin\tests-passed.txt`); `-TestsOnly` always runs them. Every DLL is built from the tree the tests passed on.
   - Compile `NppMarkdownNext.dll` for x64, and for x86 and ARM64 when their compilers are installed.
   - Copy the corresponding `WebView2Loader.dll` alongside each binary.

3. Package release archives:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\makerelease.ps1
   ```
   Release `.zip` packages for all supported architectures will be generated in the `Release/` directory.
   Packaging requires `build-info.json` from a successful build of each architecture. Source or binary changes after that build invalidate packaging (a change of line endings only does not); rebuild before retrying. Build metadata is invalidated before every compile attempt. Every build is checked before any archive is written. On a machine without the x86/ARM64 compilers, package only the current build with `.\makerelease.ps1 -Architecture x64` (an older `bin\x86` or `bin\arm64` otherwise stops the release).

### Running Unit Tests Separately

To run only the unit test suite without building release binaries:

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 -TestsOnly
```

Or compile and run directly via Clang:

```powershell
clang++ -std=c++23 -O2 -Iinclude tests/test_suite.cpp src/MarkdownParser.cpp src/BiDiEngine.cpp src/SyntaxHighlighter.cpp src/HtmlExporter.cpp src/Config.cpp -luser32 -o bin/test_suite.exe
.\bin\test_suite.exe
```

`-TestsOnly` also builds and executes `test_export_io.exe` and `test_viewer_lifecycle.exe`. These support `--case <name>` for an individual scenario. Their Win32 fault hooks exist only in test builds; clipboard tests use an in-memory fake instead of changing the user's clipboard.

Run the packaging and optional installer checks separately:

```powershell
pwsh -NoProfile -File .\tests\test_package.ps1
pwsh -NoProfile -File .\tests\test_install.ps1
```

These checks create isolated fixtures under the ignored `bin` directory and validate ZIP structure, provenance, preflight failures, target process selection, and rollback. They do not install into the user's Notepad++.

### Running Settings UI Checks

Run `python tests/run_reader_ui.py` (needs `pip install playwright` and Microsoft Edge; CI runs it too).
It builds the mock-host reader page (`tests/reader_fixture.py`) and evaluates `tests/reader_ui_test.js` in Edge:
themes, settings, language switching, reader tools, export payload, privacy of remote content and layout bounds.
For the real Notepad++ and WebView2, run `pwsh tests/reader-native-smoke.ps1 -BinaryDirectory bin` after a build (about three minutes; needs Node.js and an installed Notepad++, which it copies into an isolated portable folder under `bin\native-smoke`). It reaches the page over a loopback CDP port set through `WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS`. WebView2 ignores those overrides in elevated processes, so from an elevated terminal the test starts Notepad++ at medium integrity through a one-shot scheduled task, and stops with a clear message if that is not possible (UAC off).

## License

The plugin source is licensed under the MIT License. See [License.txt](License.txt) for details. The bundled Bearded Theme palettes retain their GPL-3.0 license; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [themes/BEARDED_LICENSE](themes/BEARDED_LICENSE).
