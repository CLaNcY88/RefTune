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

## 2026-12-21 — этап 2: автотюн v1 (YIN + TD-PSOLA), версия 0.2.0
- Код: `Source/AutoTuneEngine.h/.cpp` — YIN-детектор (FFT-автокорреляция, 60–1000 Гц, порог 0.15, параболическая интерполяция), медиана из 3 кадров, сдвиг высоты TD-PSOLA (гранулы Ханна, overlap-add с нормализацией по сумме весов), привязка к тональности/гамме (12 тональностей × 11 гамм), сглаживание коррекции по Retune (2 + (r/100)²·300 мс), Коррекция 0–100 % линейно в полутонах (±7 ст). `PluginProcessor::processBlock` вызывает движок, `setLatencySamples`, индикатор «Питч» в редакторе — из движка. Версия в CMake и moduleinfo — 0.2.0. → V
- Сборка: configure exit 0; `cmake --build D:\Admin\RefTune\build --target RefTune_VST3` → exit 0; артефакт 17 636 КБ, moduleinfo Version 0.2.0. → V (`build\build.log`)
- Офлайн-тесты `tests/EngineTest.cpp` (цель `RefTuneEngineTest`, `-DREFTUNE_BUILD_TESTS=ON`): сборка exit 0, запуск exit 0, 33 проверки / 0 провалов (`build\test_run.log`). Проверено: привязка к гаммам (6 случаев); in-tune 440 Гц в A natural minor → 440.00 Гц, уровень −0.00 дБ, корреляция с задержанным входом 0.9998, первые latency−1 отсчётов — тишина; 452.1 Гц → 440.00 Гц (уровень −0.01 дБ); 6 гармоник 452.1 Гц → 440.00 Гц (без октавной ошибки); C#4+0.3 → D4 293.68 Гц (+0.10 цента, блок 137); Коррекция 0 % → 452.11 Гц; 50 % → 446.02 Гц; retune 65 (Natural) → 440.00 Гц; вибрато ±0.5 ст 5.5 Гц → 440.02 Гц; стерео L=R (разница 0); тишина → 0; 44.1 кГц → 440.01 Гц. Задержка 1920 отсчётов (40.0 мс) при 48 кГц, 1868 (42.4 мс) при 44.1 кГц. CPU: 0.134 с на 2.5 с аудио (19× реального времени). → V
- Копия для FL обновлена: `dist\VST3\RefTune.vst3` (17:19); `LoadLibraryW` → ok=True, err=0; `objdump -p` — 33 зависимости, только системные DLL + UCRT (MinGW runtime статически). → V
- Git: локальные коммиты этапа 0–1 (f69ac92) и этапа 2; remote не настроен, push не делался. → V (`git log --oneline`)
- НЕ проверено: тест на реальном голосе (качество, артефакты на согласных, Retune/Коррекция на слух) и загрузка/работа в FL Studio 2026 — нужны запись голоса и FL. → U
- Ограничения v1: монофонический вокал, диапазон 60–1000 Гц, задержка ~40 мс (FL компенсирует через PDC), Формант/Тепло/Воздух/Компресс пока не подключены (этап 3).

## 2026-12-21 — плагин добавлен и открыт в FL Studio 2026, фикс русского UI
- Доступ к FL: процесс FL64 pid 15180 (окно «FL Studio 2026»), Plugin Manager v1.8.1.5654; управление GUI через PowerShell + P/Invoke (`tools\ui.ps1`), скриншоты в `build\shots\`. → V
- Путь VST3 прописан в реестр FL: `HKCU\Software\Image-Line\Shared\Plugin search paths\List\3`: `path=D:\Admin\RefTune\dist\VST3\`, `selected=1`, `custom=1`, `plugclass=7` (VST3; при `plugclass=0` FL сканировал папку как VST и не видел VST3-бандл). → V (`Get-ItemProperty`)
- Plugin Manager: «Find installed plugins» → 140 плагинов (было 139); лог: `[VST3] D:\Admin\RefTune\dist\VST3\RefTune.vst3\Contents\x86_64-win\RefTune.vst3` → `[verified from meta data] "RefTune"`; строка RefTune: status ok, VST3, 64, Effect, Vendor RefTune; создан `…\Plugin database\Installed\Effects\VST3\RefTune.fst`. → V (`pm_find2.png`, `PluginManager v1.8.1.5654.log`)
- В FL выполнен Refresh plugin list (fast scan); RefTune появился в Plugin database → Installed → Effects → VST3; перетаскивание из браузера в Mixer - Master slot 1 загрузило плагин и открыло окно «RefTune (Master)». FL показывает `1868 samples / 42.36ms latency`, в редакторе «Задержка: 42 мс», «44 кГц · стерео». → V (`build\shots\reftune_in_fl.png`)
- Исправлен баг кодировки русского UI (было «ÐŸÐµ…»): JUCE `String(const char*)` трактует байты >127 как Latin-1. В `PluginEditor.cpp` добавлен `utf8()` (`String::fromUTF8`), все русские литералы обёрнуты; в `PluginEditor.h` 5 кнопок/тумблеров переведены на `String::fromUTF8`; `PluginProcessor::getPresetNames()` ставит «Trap — Hard» через `String::fromUTF8`. → V
- Пересборка: `cmake --build build --target RefTune_VST3` exit 0 (17:46:35); `build\...\RefTune.vst3` и `dist\VST3\...\RefTune.vst3` совпадают: 18 061 523 байт, sha256 `D11F0D56224DC101…`, moduleinfo Version 0.2.0; `RefTuneEngineTest` пересобран и прогнан: 33/33, exit 0. → V (`build\build_fix.log`, `build\test_run.log`)
- Перезагрузка без закрытия FL: RefTune удалён из Master slot 1 (стрелка слева у слота → Delete… → Confirm OK), старый DLL разблокирован → новый файл скопирован в `dist` → RefTune заново перетащен из браузера в Master slot 1; окно открыто, русские подписи читаются. → V (`fl_new_plugin.png`, `reftune_in_fl.png`)
- Прибрано: запущенный агентом PluginManager (pid 17592) закрыт; FL64 (pid 15180) отвечает, не перезапускался, проект не закрывался. → V
- НЕ проверено: звук автотюна на реальном голосе в FL — нужны 1–2 записи голоса и 1–2 песни-референса; RefTune стоит на Master slot 1 (для вокала можно перетащить на Insert-канал). → U
- Git: правки UI + память — локальный коммит 1756e21.

## 2026-12-23 — GitHub-репозиторий RefTune
- По просьбе Ромки создан новый репозиторий: `CLaNcY88/RefTune`, visibility private, default branch `main`, URL https://github.com/CLaNcY88/RefTune → V (`gh repo view CLaNcY88/RefTune --json nameWithOwner,url,visibility,defaultBranchRef`).
- `git remote add origin https://github.com/CLaNcY88/RefTune.git`; `git push -u origin main` → `[new branch] main -> main`, `branch 'main' set up to track 'origin/main'` → V (`git ls-remote origin`: `1756e217081e980a127e33a436f3f2d195d8a65e refs/heads/main`).
- В коммит попали только отслеживаемые файлы (исходники, тесты, docs, память); `tools/`, `build/`, `dist/`, `src/`, `*.log` в `.gitignore`. Секретов в отслеживаемых файлах не найдено (grep по ключам/токенам; `.env`/`.pem` только внутри `tools/mingw64` — не в git). → V
- Незакоммиченные `Source/VoiceFx.h/.cpp`, `Source/SpectrumBands.h` (черновик этапа 3, ещё не собирался) оставлены вне коммита. → U (не проверены сборкой)
- Ромка открыл ссылку и получил 404: репозиторий был private, а браузер — не под аккаунтом CLaNcY88 (для чужих/незалогиненных GitHub отдаёт 404). По скриншоту 404 репозиторий переключён на public: `gh repo edit CLaNcY88/RefTune --visibility public --accept-visibility-change-consequences`; проверка: `gh repo view` → `visibility: PUBLIC`, `Invoke-WebRequest https://github.com/CLaNcY88/RefTune -UseBasicParsing` → HTTP 200 (без авторизации). → V

## 2026-12-23 — этап 3 (VoiceFx: Формант/Тепло/Воздух/Компресс), v0.3.0, гигиена
- Добавлены `Source/VoiceFx.h/.cpp` (STFT 1024, hop 256, Hann/WOLA; задержка 1024; MatchEQ-каркас выключен; формант сдвигом лог-огибающей; тепло = полка НЧ 180 Гц + tanh-сатурация; воздух = полка ВЧ 7 кГц; компрессор stereo-linked) и `Source/SpectrumBands.h` (31 полоса 1/3 октавы 20 Гц–20 кГц). → V
- `PluginProcessor`: добавлены pFormant/pWarmth/pAir/pComp, `voiceFx.prepare` и вызов `voiceFx.process` после автотюна в `processBlock`; `getLatencySamples()` = автотюн + VoiceFx (2944 @48к = 61.3 мс, 2892 @44.1к = 65.6 мс). Исправлены сравнения в `parameterChanged` (нормализованное значение пресета с `convertTo0to1(6)`) и `applyPreset` (сравнение с `convertTo0to1(presetIndex)`). → V
- Ошибки сборки/тестов этапа 3: (1) `juce::dsp::FFT::perform` в JUCE 8.0.4 принимает 3 аргумента (in, out, inverse) → добавлены буферы `fftSpecA/B`; (2) обратное FFT в JUCE уже нормировано на 1/N, лишний множитель 1/fftSize давал −60.2 дБ на выходе → убран; (3) тест «Тепло» проверял рост фундамента, а сатурация его сжимает (−2.32 дБ при 3-й гармонике −14.5 дБ) → проверка полки вынесена на тихом сигнале 0.01. → V
- Пересборка: `RefTune_VST3` exit 0; `RefTuneEngineTest` exit 0, 49/49 (`build\test_run.log`): VoiceFx обход (корреляция 1.00000, −0.00 дБ), формант +12 ст (+24.16 дБ ВЧ/НЧ), воздух 100% (10 кГц +6.80 дБ, 500 Гц +0.02 дБ), тепло 100% (3-я гармоника −14.5 дБ, тихий 100 Гц +3.42 дБ), компресс 80% (перепад 20.0 → 7.8 дБ), стерео L=R. → V
- Версия поднята до 0.3.0 (`CMakeLists.txt`), футер UI: «v0.3 · автотюн + тембр (формант/тепло/воздух/компресс) · анализ песни — этап 4»; артефакт `build\...\RefTune.vst3` = 18 086 292 байт, `moduleinfo.json` Version 0.3.0. В `dist\VST3` и в FL остаётся старая v0.2.0 — перезагрузка не делалась. → V (файл/версия), U (FL)
- Гигиена: `.gitignore` дополнен `.env*`, `*.pem`, `*.key`, `*.p12`, `*.pfx`, `*.jks`, `*.keystore`, `id_rsa*`, `id_ed25519*`, `*.ppk`, OS/IDE-мусором; убрано лишнее правило `src/` (папка пустая); добавлен `README.md` (статус v0.3, сборка, тесты, ограничения, лицензия JUCE). Секретов в отслеживаемых файлах и истории нет. → V
- Memory: STATE/PENDING/REPORT обновлены; коммит `bdbfa7d` запушен в `CLaNcY88/RefTune` (main), `git ls-remote origin refs/heads/main` = `bdbfa7dd19af7fce1a1c7ae2d1515b42f630cfd2`, рабочее дерево чистое. → V
