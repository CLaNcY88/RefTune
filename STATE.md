# STATE — RefTune

Обновлено: 2026-12-20

## Где мы сейчас
- Этап 0 (сборка VST3) — СДЕЛАН: получен `RefTune.vst3` (VST 3.7.12, категория Fx), проверена загрузка DLL.
- Этап 1 (окно по макету) — код готов и собран; визуальная проверка внутри FL Studio ещё НЕ сделана (ждём пользователя).
- Следующий шаг: пользователь добавляет папку `D:\Admin\RefTune\dist\VST3` в FL Studio и проверяет загрузку/окно; затем этап 2 — автотюн.

## Факты (V — проверено, U — нет, S — устарело)
- [V 2026-12-20] FL Studio 2026: `D:\Program Files\Image-Line\FL Studio 2026\FL64.exe`.
- [V 2026-12-20] Тулчейн в `D:\Admin\RefTune\tools` (портативно, без установки в систему): MinGW-w64 winlibs `g++ 16.2.0` (x86_64-ucrt-posix-seh), CMake 4.5.2, Ninja 1.13.2.
- [V 2026-12-20] JUCE 9.0.7 не поддерживает MinGW (`#error "MinGW is not supported"`), поэтому используется JUCE 8.0.4 (`tools\JUCE804`) с локальными патчами под MinGW/GCC 16 (список в REPORT.md).
- [V 2026-12-20] `cmake -S D:\Admin\RefTune -B D:\Admin\RefTune\build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++` → exit 0.
- [V 2026-12-20] `cmake --build D:\Admin\RefTune\build --target RefTune_VST3` → exit 0; артефакт `build\RefTune_artefacts\Release\VST3\RefTune.vst3\Contents\x86_64-win\RefTune.vst3` (15 223 КБ), `moduleinfo.json` создан (Name RefTune, Version 0.1.0, Class "Audio Module Class", Category Fx).
- [V 2026-12-20] DLL грузится: `LoadLibraryW` → handle≠0, err=0 (PowerShell P/Invoke). Зависимости только от системных DLL + UCRT, MinGW runtime DLL (libgcc/libstdc++/winpthread) встроены статически (`objdump -p`).
- [V 2026-12-20] В DLL встроен манифест Common Controls 6.0 (ресурс `2 24`, `Source/RefTune_manifest.rc`), иначе импорт `TaskDialogIndirect` не находится в `comctl32.dll` v5.82.
- [V 2026-12-20] Копия для FL: `D:\Admin\RefTune\dist\VST3\RefTune.vst3\Contents\x86_64-win\RefTune.vst3`.
- [V 2026-12-20] `C:\Program Files\Common Files\VST3` не существует и недоступен без администратора; пользовательских папок VST у FL не найдено → папку `D:\Admin\RefTune\dist\VST3` нужно добавить в FL Studio вручную.
- [U] Загрузка плагина и вид окна в FL Studio 2026 — не проверено (нужен пользователь).
- [U] Автотюн, анализ песни, MatchEQ — этапы 2 и 4, ещё не реализованы.
