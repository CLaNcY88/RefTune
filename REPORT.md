# REPORT — журнал проверок RefTune

## 2026-12-20 — старт
- Проверено окружение (PowerShell): FL 2026 на D:, git есть, node на D:, python 3.14.6; нет cl/cmake/dotnet/vswhere; C: 0.7 ГБ, D: 38.2 ГБ; пользователь не администратор; корень D: не пишется, D:\Admin и рабочая папка — пишутся. → V
- Созданы docs/PLAN.md и docs/ui-mockup.html в `D:\Admin\RefTune\docs` (write → Created). → V
- Макет открыт в браузере OpenCode: `ref-tune-ui.html`, размер окна 929×695, 6 ручек, overflowX=false. → V
- Решение по тулчейну: портативный MinGW-w64 + CMake + Ninja + JUCE в `D:\Admin\RefTune\tools` (без установки в систему, без прав админа).

## 2026-12-21 — этапы 0–1: сборка VST3 и каркас окна
- Скачаны и распакованы в `tools\`: winlibs MinGW-w64 (g++ 16.2.0 UCRT posix-seh), CMake 4.5.2, Ninja 1.13.2, JUCE 9.0.7 и JUCE 8.0.4. → V (`g++ --version`, `cmake --version`, `ninja --version`).
- JUCE 9.0.7 не собирается с MinGW (`modules\juce_core\system\juce_TargetPlatform.h:113: #error "MinGW is not supported"`). Взят JUCE 8.0.4. → V
- Локальные патчи JUCE 8.0.4 под MinGW/GCC 16 (только в `tools\JUCE804`):
  - `juce_core.h`: принудительные `<cstring> <cstdint> <cstdio> <cstdlib> <cstddef>` (GCC 13+ убрал транзитивные include);
  - `juce_SystemStats_windows.cpp`: `callCPUID` через `<cpuid.h>` `__get_cpuid` вместо MSVC `__cpuid`;
  - `juce_JPEGLoader.cpp`: `using ::boolean` для MinGW;
  - `juce_UIATextProvider_windows.h`: заглушки констант `CaretPosition_*`, которых нет в MinGW-заголовках;
  - `juce_Direct2DResources_windows.cpp`: `__uuidof(device)` → `__uuidof(IDXGIDevice)` (MinGW не умеет uuidof по типу переменной); то же для `surface`;
  - `juce_WindowsMediaAudioFormat.cpp`: `#include <nserror.h>` (там `NS_E_NO_MORE_SAMPLES`);
  - `extras\Build\juceaide`: линковка системных lib (wininet, winmm, dwmapi, d2d1, d3d11, dcomp, dxgi, dbghelp, imm32, comctl32, sapi и др. — MSVC берёт их из `#pragma comment(lib)`), `-static`, и манифест Common Controls 6.0 (ресурс `1 24`) — без него `juceaide.exe` не стартовал (0xC0000139: `comctl32.dll` v5.82 без `TaskDialogIndirect`).
- `CMakeLists.txt`: `juce_add_plugin(RefTune ... FORMATS VST3)`, MinGW-опции через `INTERFACE` (RefTune — INTERFACE-цель), `-static` (нет зависимостей от libgcc/libstdc++/libwinpthread), системные lib, `Source/RefTune_manifest.rc` в цели `RefTune_VST3` (манифест Common Controls 6.0, ресурс `2 24` — для DLL нужен ID 2).
- Написаны `Source/PluginProcessor.h/.cpp`, `Source/RefTuneLookAndFeel.h`, `Source/PluginEditor.h/.cpp`: окно 960×660 по макету, 6 ручек (Retune/Коррекция/Формант/Тепло/Воздух/Компресс), пресеты (Natural, Pop, R&B, Trap — Hard, Soft, Robot, Custom + свои JSON в `Документы\RefTune\presets`), тональность/гамма/авто, зона референса (drag&drop + диалог выбора файла), индикаторы, нижняя панель. `processBlock` пока сквозной passthrough.
- Сборка: `cmake -S D:\Admin\RefTune -B D:\Admin\RefTune\build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++` → exit 0; `cmake --build ... --target RefTune_VST3` → exit 0. → V (`build\configure.log`, `build\build.log`).
- Проверка артефакта: `build\RefTune_artefacts\Release\VST3\RefTune.vst3\Contents\x86_64-win\RefTune.vst3` 15 223 КБ; `moduleinfo.json`: Name RefTune, Version 0.1.0, Category Fx, VST 3.7.12. → V
- `LoadLibraryW` на собранный .vst3 → handle≠0, err=0; `objdump -p` — только системные DLL и UCRT (MinGW runtime статически). → V
- Копия для FL: `dist\VST3\RefTune.vst3\...`. → V (`Test-Path` true).
- НЕ проверено: загрузка и вид плагина в FL Studio 2026 (нужен пользователь: добавить папку `D:\Admin\RefTune\dist\VST3` в Plugin Manager). → U
