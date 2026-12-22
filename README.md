# RefTune

VST3-плагин для FL Studio 2026: автотюн по пресетам + подстройка тембра голоса под референс-песню.

> Цель — сходство по настроению/стилю/тембру (реалистично ~60–80 %), а не клонирование голоса «один в один». RVC и подобного здесь нет.

## Что уже работает (v0.3.0)

- **Этап 0–1:** сборка VST3, окно 960×660 по макету, русский UI, сохранение состояния и своих пресетов (JSON в `%APPDATA%\RefTune\presets`).
- **Этап 2 — автотюн:** YIN-детектор высоты (60–1000 Гц), медиана из 3 кадров, сдвиг TD-PSOLA, привязка к 12 тональностям × 11 гаммам. Ручки: Retune, Коррекция.
- **Этап 3 — тембр:** Формант (сдвиг спектральной огибающей, ±12 полутонов), Тепло (полка НЧ + сатурация), Воздух (полка ВЧ), Компресс (stereo-linked). Встроенные пресеты: Natural, Pop, R&B, Trap — Hard, Soft, Robot + свои.
- **В работе (этап 4):** анализ песни-референса (MP3/WAV/FLAC/OGG, ключ/гамма, BPM, яркость, 31-полосная кривая тембра), MatchEQ, сохранение профилей и отображение кривой в UI.

## Тракт

```
Вход → Автотюн (питч + сдвиг в ноту гаммы) →
      Голосовой FX: MatchEQ (этап 4) + Формант → Тепло → Воздух → Компресс → Выход
```

## Сборка (Windows, MinGW-w64 + CMake + Ninja)

Тулчейн и JUCE 8.0.4 лежат локально в `tools/` и в репозиторий не входят (см. `.gitignore`).
JUCE 9 не поддерживает MinGW, поэтому используется JUCE 8.0.4 с локальными патчами под MinGW/GCC 16.

```powershell
$env:PATH = "D:\Admin\RefTune\tools\mingw64\bin;D:\Admin\RefTune\tools\cmake\bin;D:\Admin\RefTune\tools\ninja;" + $env:PATH

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DREFTUNE_BUILD_TESTS=ON

cmake --build build --target RefTune_VST3
cmake --build build --target RefTuneEngineTest
.\build\RefTuneEngineTest_artefacts\Release\RefTuneEngineTest.exe
```

Готовый бандл: `build\RefTune_artefacts\Release\VST3\RefTune.vst3` (папка, внутри `Contents\x86_64-win\RefTune.vst3`).

## Тесты

`tests/EngineTest.cpp` — офлайн-проверки без FL Studio (49 проверок в v0.3.0):

- автотюн: точность высоты, гармоники, вибрато, Retune/Коррекция, стерео, 44.1/48 кГц, тишина, CPU;
- VoiceFx: прозрачный обход (WOLA), сдвиг форманта, полка ВЧ, тепло (полка НЧ + 3-я гармоника), компрессор, стерео.

## Структура

- `Source/` — код плагина (`PluginProcessor`, `PluginEditor`, `AutoTuneEngine`, `VoiceFx`, `SpectrumBands.h`).
- `tests/EngineTest.cpp` — офлайн-тесты DSP.
- `docs/PLAN.md` — план этапов; `docs/ui-mockup.html` — макет UI.
- `STATE.md`, `PENDING.md`, `REPORT.md` — память проекта: факты со статусами V/U/S, следующие шаги, журнал проверок.

## Ограничения

- Автотюн v1 рассчитан на монофонический вокал (60–1000 Гц); для реального голоса качество ещё не проверялось на слух.
- Задержка тракта: автотюн 1920/1868 отсчётов + VoiceFx 1024 отсчёта (итого ~65 мс на 44.1 кГц, ~61 мс на 48 кГц); FL Studio компенсирует её через PDC.
- Ключ/гамма по полному миксу может ошибаться — в UI можно поправить вручную.

## Лицензия

Код RefTune — учебный проект. JUCE 8.0.4 имеет собственную лицензию (AGPLv3 / коммерческая), перед распространением бинарников проверьте её условия.
