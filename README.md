# Separatrrr

**English** · [Português (BR)](README.pt-BR.md) · [Français](README.fr.md)

![Separatrrr screenshot](screenshot.png)

Separatrrr is a Windows file separator. It scans a folder, filters the files by name, folder and type, warns about duplicates and missing required files, and copies the result to a target folder.

The interface is built with [Dear ImGui](https://github.com/ocornut/imgui) (Win32 + DirectX 11).

## Features

- Recursive search in a folder, with cancel support.
- Filters by file name, folder path and required file type, with *Contains (Inclusive)*, *Contains (Exclusive)* and *Doesn't Contain* modes.
- Filter presets saved as CSV files (`filter*.csv`), with import, export and delete.
- Reference list in CSV: the expected files are checked against the searched folder.
- Warnings for duplicate files and missing required files, with CSV export.
- Pick, file by file, which items to copy (the *Copy* column).
- Export in the background, with progress bar, cancel button and per-file error report.

## Language and theme

Separatrrr detects the settings of your system on the first run:

- **Language:** Portuguese if your Windows language is Portuguese, French if it is French, English for any other language.
- **Theme:** dark or light, following the "App mode" setting of Windows.

You can change both at any time using the drop-down menus at the bottom right of the window. Your choice is saved in `Separatrrr.ini`, next to the executable, and takes priority over the automatic detection.

## Building (Code::Blocks)

1. Requirements: Code::Blocks with the **GNU GCC (MinGW)** compiler and Windows 8.1 or later.
2. Open `Separatrrr.cbp`.
3. Select the **Release** target and click *Build*.
4. The executable is created at `bin/Release/Separatrrr.exe`.

Build from the project folder: the icon is referenced as `src/app.ico`.

The executable is **portable**: it is statically linked and only depends on DLLs that already come with Windows. Copy it to any folder and run it. Presets, `Separatrrr.ini` and exported warnings are stored next to the `.exe`.

## Project layout

```
src/main.cpp        logic and interface
src/i18n.h          translations (EN-US, PT-BR, FR-FR)
src/resources.rc    icon and version information
src/app.ico         application icon
imgui/              Dear ImGui (vendored)
exemplo_teste/      sample folder for testing
Separatrrr.cbp      Code::Blocks project
```

## Quick test

1. In *Search Folder*, choose `exemplo_teste/projeto`.
2. Click *Search Files*.
3. In *File List*, choose `exemplo_teste/projeto/lista.csv` and enable *Choose file list header* (column `Nome`).
4. The warnings show duplicates (`suporte.step`, `eixo.step`) and missing required files.
5. Uncheck items in the *Copy* column and click *Export To Target*.

## License

This project is released into the public domain under the [Unlicense](UNLICENSE).

Dear ImGui, included in `imgui/`, is distributed under the MIT license. See `imgui/LICENSE.txt`.
