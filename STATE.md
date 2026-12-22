# STATE — RefTune

Обновлено: 2026-12-23

## Где мы сейчас
- Этап 0 (сборка VST3) — СДЕЛАН (V).
- Этап 1 (окно по макету) — код готов, собран; окно проверено вживую в FL Studio 2026 (V 2026-12-21), русский текст в UI исправлен (V).
- Этап 2 (автотюн v1) — код готов, собран в артефакт v0.2.0, офлайн-тесты 33/33 пройдены (V); плагин загружен в FL Studio (Master, slot 1), окно открыто, FL видит задержку 1868 сэмплов / 42.36 мс (V); проверка на реальном голосе — НЕ сделана (U).
- Следующий шаг: пользователь проверяет звук с микрофоном/вокалом в FL и присылает 1–2 записи голоса (WAV) + 1–2 песни-референса; агент делает этап 3 (Формант/Тепло/Воздух/Компресс + доводка пресетов).

## Факты (V — проверено, U — нет, S — устарело)
- [V 2026-12-20] FL Studio 2026: `D:\Program Files\Image-Line\FL Studio 2026\FL64.exe`.
- [V 2026-12-20] Тулчейн в `D:\Admin\RefTune\tools` (портативно, без установки в систему): MinGW-w64 winlibs `g++ 16.2.0` (x86_64-ucrt-posix-seh), CMake 4.5.2, Ninja 1.13.2.
- [V 2026-12-20] JUCE 9.0.7 не поддерживает MinGW (`#error "MinGW is not supported"`), поэтому используется JUCE 8.0.4 (`tools\JUCE804`) с локальными патчами под MinGW/GCC 16 (список в REPORT.md).
- [V 2026-12-20] `cmake -S D:\Admin\RefTune -B D:\Admin\RefTune\build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++` → exit 0.
- [V 2026-12-21] `cmake --build D:\Admin\RefTune\build --target RefTune_VST3` → exit 0; артефакт v0.2.0: `build\RefTune_artefacts\Release\VST3\RefTune.vst3\Contents\x86_64-win\RefTune.vst3` (17 636 КБ) + `moduleinfo.json` (Name RefTune, Version 0.2.0, Class "Audio Module Class", Category Fx, VST 3.7.12).
- [V 2026-12-21] `LoadLibraryW` на `dist\VST3\RefTune.vst3\...\RefTune.vst3` → handle≠0, err=0; `objdump -p` — 33 зависимости, только системные DLL + UCRT (MinGW runtime статически).
- [V 2026-12-20] В DLL встроен манифест Common Controls 6.0 (ресурс `2 24`, `Source/RefTune_manifest.rc`), иначе импорт `TaskDialogIndirect` не находится в `comctl32.dll` v5.82.
- [V 2026-12-21] Копия для FL обновлена после фикса UI: `D:\Admin\RefTune\dist\VST3\RefTune.vst3` (18 061 523 байт, 17:46:35, sha256 `D11F0D56224DC101…`), совпадает с `build\...\RefTune.vst3`; `moduleinfo.json` Version 0.2.0.
- [V 2026-12-21] Плагин добавлен в FL Studio 2026 агентом: путь `D:\Admin\RefTune\dist\VST3\` прописан в `HKCU\Software\Image-Line\Shared\Plugin search paths\List\3` (`plugclass=7` = VST3, `selected=1`, `custom=1`); Plugin Manager 1.8.1.5654 нашёл RefTune (Effect, VST3, 64 bit, status ok) и создал `…\FL Studio\Presets\Plugin database\Installed\Effects\VST3\RefTune.fst`; в FL выполнен Refresh plugin list (fast scan), RefTune виден в Plugin database → Installed → Effects → VST3.
- [V 2026-12-21] RefTune загружен в FL Studio 2026 (Master, slot 1), окно открыто и проверено визуально: заголовок «RefTune (Master)», все русские подписи читаются, FL в статусе показывает `1868 samples / 42.36ms latency`; скриншот `build\shots\reftune_in_fl.png`. FL64 pid 15180 работал без перезапуска, проект не закрывался; запущенный агентом PluginManager закрыт.
- [V 2026-12-21] Исправлена кодировка русских строк UI: JUCE `String(const char*)` трактует байты >127 как Latin-1, поэтому все не-ASCII литералы переведены на `String::fromUTF8`/`utf8()` (`PluginEditor.h/.cpp`, `PluginProcessor.cpp::getPresetNames`). Пересборка `RefTune_VST3` 17:46:35 exit 0; `RefTuneEngineTest` пересобран и прогнан: 33/33, exit 0 (`build\test_run.log`).
- [V 2026-12-23] GitHub-репозиторий создан по просьбе Ромки: `CLaNcY88/RefTune`, remote `origin` = `https://github.com/CLaNcY88/RefTune.git`; ветка `main` запушена, `origin/main` = `1756e21` и затем `94b5834` (проверено `git ls-remote origin`); gh CLI залогинен как `CLaNcY88` (scopes repo, workflow). Push/commit в этот репозиторий разрешены Ромкой (V 2026-12-23).
- [V 2026-12-23] Сначала репозиторий был private → у Ромки открылась 404 (браузер не под аккаунтом CLaNcY88); по скриншоту 404 переключён на public: `gh repo edit CLaNcY88/RefTune --visibility public --accept-visibility-change-consequences`; `gh repo view` → `visibility: PUBLIC`; `Invoke-WebRequest https://github.com/CLaNcY88/RefTune` → HTTP 200.
- [V 2026-12-21] Этап 2, код: `Source/AutoTuneEngine.h/.cpp` — YIN-детектор (FFT-автокорреляция, 60–1000 Гц, порог 0.15, параболическая интерполяция), медиана из 3 кадров, сдвиг высоты TD-PSOLA (гранулы Ханна, OLA с нормализацией по сумме весов), привязка к 12 тональностям × 11 гаммам, сглаживание коррекции по Retune (2 + (r/100)²·300 мс), Коррекция 0–100 % линейно в полутонах (±7 ст). `processBlock` вызывает движок, `setLatencySamples`, индикатор «Питч» в окне — из движка.
- [V 2026-12-21] Задержка движка: 1920 отсчётов = 40.0 мс при 48 кГц; 1868 = 42.4 мс при 44.1 кГц.
- [V 2026-12-21] Офлайн-тесты `tests/EngineTest.cpp` (цель `RefTuneEngineTest`, `-DREFTUNE_BUILD_TESTS=ON`): 33 проверки, 0 провалов (`build\test_run.log`). Ключевое: 452.1 Гц → 440.00 Гц; 6 гармоник → 440.00 Гц; C#4+0.3 → D4 293.68 Гц (блок 137); Коррекция 0 % → 452.11 Гц; 50 % → 446.02 Гц; retune 65 → 440.00 Гц; вибрато ±0.5 ст 5.5 Гц → 440.02 Гц; in-tune 440 → 440.00 Гц (корреляция с задержанным входом 0.9998); стерео L=R; тишина → 0; 44.1 кГц → 440.01 Гц; CPU 0.134 с на 2.5 с аудио (19× реального времени).
- [U] Автотюн на реальном голосе (качество, артефакты, Retune/Коррекция на слух) — не проверено (только синтетика; плагин уже открыт в FL на Master slot 1).
- [U] Формант/Тепло/Воздух/Компресс (этап 3), анализ песни и MatchEQ (этап 4) — не реализованы.
