
<div align="center">
  <img src="./docs/img/IMG_4435.jpg" alt="RP2040-GNUBoy Photo" width="380">
  <img src="./docs/img/IMG_4436.jpg" alt="RP2040-GNUBoy Photo" width="380">
  <h1>🎮 RP2040-GNUBoy</h1>
  <p><strong>Game Boy (Color) эмулятор на Raspberry Pi RP2040</strong></p>
  <p>
    <img src="https://img.shields.io/badge/license-GPLv2-blue.svg" alt="License">
    <img src="https://img.shields.io/badge/platform-RP2040-red.svg" alt="Platform">
    <img src="https://img.shields.io/badge/version-1.2.2-brightgreen.svg" alt="Version">
    <img src="https://img.shields.io/badge/build-CMake-purple.svg" alt="Build">
  </p>
  <p><i>Форк SDL2-GNUBoy с частичной загрузкой ROM во flash, звуком через PWM и планами на вибрацию</i></p>
</div>

---

## 📋 О проекте

**RP2040-GNUBoy** — это порт легендарного эмулятора Game Boy (Color) **GNUBoy** на микроконтроллер **Raspberry Pi RP2040**. Проект базируется на наработках [SDL2-GNUBoy](https://github.com/AlexOberhofer/SDL2-GNUBoy) от Alex Oberhofer, который в свою очередь является современной SDL2-адаптацией классического открытого эмулятора Laguna и Gilgamesh (2000–2001).

```
GNUBoy (Laguna & Gilgamesh, 2000)
  └─→ SDL2-GNUBoy (Alex Oberhofer, 2020) — SDL2, геймпад, rumble
      └─→ RP2040-GNUBoy (Stanislav B.) — микроконтроллер, flash-загрузка, PWM-звук
```

Эмулятор рассчитан на **Waveshare 1.3inch LCD (240×240)**, но легко портируется на любые устройства на базе RP2040 (Pi Pico, Pimoroni PicoSystem и др.).

---

## ✨ Что мы сделали

### 📦 Частичная загрузка ROM во Flash

Одна из ключевых фич порта — **умная система загрузки игр с SD-карты напрямую во flash-память RP2040**.

```
SD-карта ──→ Частичная загрузка во Flash (до 1.5 МБ) ──→ XIP zero-latency доступ
                └─→ Банки за пределами 1.5 МБ → LRU/LFU кэш с SD + prefetch на Core 1
```

Если ROM меньше 1.5 МБ — целиком копируется во flash и работает с нулевой задержкой через XIP.
Если ROM больше 1.5 МБ — первые 1.5 МБ загружаются во flash, а старшие банки подгружаются с SD-карты через **LRU/LFU кэш с prefetch-движком на втором ядре RP2040**. Это позволяет запускать даже крупные ROM (например, Pokemon Crystal ~2 МБ) без лагов.

**Технические детали:**
- `sys/pico/sdrom.c` — полная реализация: FatFS инициализация, Fast-Seek CLMT, bank cache, multicore prefetch
- Flash layout: `0x000000–0x07FFFF` (программа, ~300 КБ) + `0x080000–0x1FFFFF` (ROM, до 1.5 МБ)
- Безопасная запись: Core 1 блокируется через `multicore_lockout_start_blocking()` во время записи flash

### 🔊 Звук через PWM

Полноценный звук через **PWM на GPIO 0 (BUZZER_PIN)**:

- Частота дискретизации: **22 050 Гц**
- 4 канала Game Boy APU: 2 квадратных, 1 Wave, 1 Noise (эмуляция `src/sound.c`)
- Регулировка громкости в игре (0–100%, шаг 10%)
- Стартовый джингл: **C-E-G** (до-ми-соль)
- **Хоткеи:** `SELECT + UP` / `SELECT + DOWN` — громкость +/– 10%

### 🖥 Видео и управление

- **ST7789** 240×240 через PIO + DMA (62.5 МГц SPI)
- **1.5x скелинг** (160×144 → 240×216) — идеально для квадратных экранов
- **GPIO-кнопки:** D-pad + A/B/Start/Select
- **4 палитры** для классических GB игр (Pastel Blue, Classic Green, Pastel Orange, Pastel Purple)
- **Внутриигровое меню:** выбор ROM, яркость, громкость, палитры
- **System clock:** 250 МГц (overclock)

---

## 🗺 Планы

### 📳 Вибрация / Haptic Feedback

Ядро эмулятора уже поддерживает **MBC RUMBLE** (типы картриджей 0x1C–0x1E, бит 3 регистра банка). На десктопной SDL2-версии это работает через `SDL_GameControllerRumble()`.

**Задача для RP2040:**
- Добавить GPIO-выход на вибромотор (haptic actuator)
- Связать `mbc.rumble_state` с ШИМ-сигналом на пине
- Реализовать поддержку в слое `sys/pico/`
- Настроить переменную `joy_rumble_strength` для регулировки силы вибрации

Желающие помочь — велком к PR! 🙌

### 🔜 В очереди

- 💾 **Файловая система** — поддержка сохранений (SRAM) и save states
- 🖥 **Поддержка других экранов** (ILI9341 и др.)
- ♻ **Рефакторинг video.cpp** — абстрактный слой для лёгкой смены дисплеев
- 🧪 **Регрессионное тестирование** — прогон blargg test ROMs

---

## 📸 Фотографии и скриншоты

<div align="center">
  <img src="./docs/img/Petris_on_Pico.jpg" alt="Petris на Pico" width="360">
</div>

<div align="center">
  <table>
    <tr>
      <th>GB</th>
      <th>GBC</th>
    </tr>
    <tr>
      <td><img src="./docs/img/drmario.PNG" width="200"></td>
      <td><img src="./docs/img/lemmings.PNG" width="200"></td>
    </tr>
    <tr>
      <td><img src="./docs/img/supermarioland.PNG" width="200"></td>
      <td><img src="./docs/img/pkmnyellow.PNG" width="200"></td>
    </tr>
    <tr>
      <td><img src="./docs/img/tetris.PNG" width="200"></td>
      <td><img src="./docs/img/pkmncrystal.PNG" width="200"></td>
    </tr>
  </table>
</div>

---

## ⚙️ Характеристики железа

| Параметр | Значение |
|----------|----------|
| **MCU** | Raspberry RP2040 (Dual Cortex-M0+, 250 МГц) |
| **Flash** | 2 MB (1.5 MB для ROM) |
| **RAM** | 264 KB |
| **Дисплей** | ST7789 240×240 (SPI, PIO + DMA, 62.5 МГц) |
| **Аудио** | PWM, GPIO 0, 22.05 кГц |
| **SD-карта** | SPI0, 33 МГц, MOSI=GP19, MISO=GP20, CS=GP21, SCK=GP22 |
| **Кнопки** | 8 × GPIO (D-pad + A/B/Start/Select) |
| **USB** | TinyUSB (последовательный порт для отладки) |

---

## 🎮 Управление (RP2040 / Waveshare 1.3 LCD)

### В игре

| Кнопка | GPIO | Действие |
|--------|------|----------|
| Вверх | 16 | D-pad Вверх |
| Вниз | 14 | D-pad Вниз |
| Влево | 13 | D-pad Влево |
| Вправо | 17 | D-pad Вправо |
| A | 3 | A |
| B | 6 | B |
| SELECT | 26 | Select |
| START | 27 | Start |

### Хоткеи (в игре)

| Комбинация | Действие |
|------------|----------|
| `START + L/R` | Меню яркости |
| `SELECT + L/R` | Выбор палитры |
| `SELECT + UP` | Громкость +10% |
| `SELECT + DOWN` | Громкость −10% |

### Меню загрузки

При старте показывается меню выбора игры. Навигация: **Вверх/Вниз** — выбор, **A** — старт, **START** — яркость, **SELECT** — громкость/палитра.

---

## 🎨 Палитры GB Color

Доступны 4 палитры для оригинальных Game Boy (не Color) игр:

| # | Название |
|---|----------|
| 0 | Пастельно-синий |
| 1 | Классический зелёный |
| 2 | Пастельно-оранжевый |
| 3 | Пастельно-фиолетовый |

---

## 🔧 Сборка

### RP2040

```sh
# Установите тулчейн (пример для Ubuntu)
sudo apt install cmake gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib

# Настройка PICO SDK (либо локально, либо через PICO_SDK_FETCH_FROM_GIT=on)
mkdir build && cd build
cmake ..
make
```

Для других плат: `cmake -DPICO_BOARD=pico_w ..`

Подробнее — в [документации Pico SDK](https://datasheets.raspberrypi.com/pico/getting-started-with-pico.pdf).

### Десктоп (SDL2)

См. `makefile.linux`, `makefile.macos`, `makefile.mingw` для соответствующих платформ.

---

## 🧬 Структура репозитория

```
/ ──┬── src/          # Ядро эмулятора (CPU, память, звук, видео)
    ├── include/      # Заголовочные файлы GNUBoy
    ├── sys/          # Платформозависимый код
    │   ├── pico/     ★ Основная цель — RP2040 (audio, sdrom, input, st7789)
    │   ├── sdl2/     # Десктопная версия (SDL2)
    │   ├── linux/    # Linux sys layer
    │   └── dummy/    # Заглушки
    ├── lib/          # Сторонние библиотеки (FatFS, gz, xz)
    ├── assets/       # Встроенные ROM (rom.c, generate_roms.py)
    ├── docs/         # Документация, скриншоты
    ├── rc/           # Примеры конфигов
    └── build/        # Сборочная директория
```

---

## 📜 Лицензия и благодарности

- **GNUBoy** (Laguna & Gilgamesh) — [GNU GPL v2](LICENSE.md)
- **SDL2-GNUBoy** (Alex Oberhofer) — [GitHub](https://github.com/AlexOberhofer/SDL2-GNUBoy)
- **RP2040 порт** — Stanislav Blindovskii ([@Pardok](https://github.com/Pardok))
- **Petris GBC** — [bbbbbr/Petris](https://github.com/bbbbbr/Petris) (встроенный демо-ROM)
- **PicoSystem SDK / 32blit SDK** — основа для порта

Полный список участников — в [CREDITS](docs/gnuboy-legacy/CREDITS).
