# Minecraft C++ Injector

Standalone Windows x64 injector for native C++ DLLs (not for Java `.jar` mods like Fabric, Forge, or NeoForge). This folder contains the injector only; it does not include a Minecraft client DLL.

## Build

Requirements: Windows, CMake 3.20 or newer, and Visual Studio C++ build tools.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release

```

The executable is written to `build/release/injector.exe`.

## Use

Place your own DLL beside `injector.exe` and name it `hvhclient.dll`, or pass its path as the first argument. The injector searches for the process owning a visible Minecraft window. If it cannot find one, it tries `javaw.exe`, then `java.exe`.

```powershell
.\injector.exe .\your-client.dll

```

To select a process explicitly, pass its PID or executable name as the second argument:

```powershell
.\injector.exe .\your-client.dll 12345

```

The injector supports 64-bit targets. It prints colored progress and error messages, then waits five seconds after a successful load.

## License & Usage

Licensed under the **MIT License**. See [LICENSE](https://www.google.com/search?q=LICENSE) for the full text. Preserve the copyright and license notice when redistributing this software.

> [!NOTE]
> You are permitted to use, modify, and build your own Minecraft clients/hacks using this injector, and sell your own projects/clients that use this code.
> Do not repackage or sell this repository or its unmodified source/binaries as-is. Do not remove the attribution or claim the original injector as your own work.
