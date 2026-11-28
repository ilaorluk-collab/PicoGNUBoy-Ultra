
<div align="center">
  <img src="./docs/img/pico_gnuboy_hardware.jpg" alt="PicoGNUBoy-Ultra Hardware" width="480">
  <br>
  <img src="./docs/img/IMG_4435.jpg" alt="PicoGNUBoy-Ultra Front" width="360">
  <img src="./docs/img/IMG_4436.jpg" alt="PicoGNUBoy-Ultra Screen" width="360">
  <h1>🎮 PicoGNUBoy-Ultra</h1>
  <p><strong>Game Boy (Color) эмулятор на Raspberry Pi RP2040 с цифровым звуком I2S (MAX98357A)</strong></p>
  <p>
    <img src="https://img.shields.io/badge/platform-RP2040-red.svg" alt="Platform">
    <img src="https://img.shields.io/badge/audio-I2S%20MAX98357A-success.svg" alt="Audio">
    <img src="https://img.shields.io/badge/display-ST7789%20240x240-orange.svg" alt="Display">
    <img src="https://img.shields.io/badge/storage-MicroSD%20FatFS-blue.svg" alt="Storage">
    <img src="https://img.shields.io/badge/build-CMake-purple.svg" alt="Build">
    <img src="https://img.shields.io/badge/license-GPLv2-blue.svg" alt="License">
  </p>
  <p>
    <code>rp2040</code> • <code>raspberry-pi-pico</code> • <code>gameboy</code> • <code>emulator</code> • <code>i2s-audio</code> • <code>max98357a</code> • <code>st7789</code> • <code>diy-console</code>
  </p>
  <p><i>Форк GNUBoy с частичной загрузкой ROM во flash, чистым цифровым звуком через I2S (MAX98357A), настраиваемой яркостью и темами</i></p>
</div>

---

## ⚡ Быстрый старт (прошивка без сборки)

Если вы хотите сразу играть без установки тулчейна и компиляции из исходников:
1. Скачайте готовый файл 👉 **[`bin/picognuboy_ultra.uf2`](./bin/picognuboy_ultra.uf2)**
2. Зажмите кнопку **BOOTSEL** на плате Raspberry Pi Pico и подключите её к компьютеру через USB.
3. В системе появится съёмный диск **`RPI-RP2`**.
4. Просто скопируйте файл `picognuboy_ultra.uf2` на диск **`RPI-RP2`** — Pico автоматически прошьётся, перезагрузится и запустит эмулятор!

---

## 📋 О проекте

**PicoGNUBoy-Ultra** — это прокачанный порт легендарного эмулятора Game Boy (Color) **GNUBoy** на микроконтроллер **Raspberry Pi RP2040** с полноценным цифровым звуком по шине I2S, аппаратным масштабированием и поддержкой карт памяти MicroSD.

```
GNUBoy (Laguna & Gilgamesh, 2000)
  └─→ SDL2-GNUBoy (Alex Oberhofer, 2020) — SDL2, геймпад, rumble
      └─→ RP2040-GNUBoy (Stanislav B.) — базовый порт на RP2040, flash-кэш
          └─→ PicoGNUBoy-Ultra — I2S звук (MAX98357A), ШИМ-яркость, удобное меню, хоткеи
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

### 🔊 Цифровой звук через I2S (MAX98357A)

Качественный чистый стерео/моно звук через внешний I2S ЦАП-усилитель **MAX98357A (Class D 3.2W)**:

- **Аппаратный драйвер:** отдельный автомат **PIO1** (`sys/pico/audio_i2s.pio`), не конфликтующий с дисплеем на `PIO0` и SD-картой
- **Частота дискретизации:** **22 050 Гц**, 16-битный PCM выход
- **Распиновка (верхний ряд Pico):**
  - `DIN` (Data In) → **GPIO 0** (Pin 1)
  - `BCLK` (Bit Clock) → **GPIO 1** (Pin 2)
  - `GND` (Земля) → **GND** (Pin 3)
  - `LRC` (Word Select) → **GPIO 2** (Pin 4)
  - `VIN` (Питание) → **VBUS** (Pin 40, +5V от USB)
- **Чистота звука:** калиброванный уровень без клиппинга/хрипа и плавное удержание сэмпла между кадрами без щелчков
- 4 канала Game Boy APU: 2 квадратных, 1 Wave, 1 Noise (полная эмуляция `src/sound.c`)

### 🖥 Видео, меню и управление

- **ST7789** 240×240 через PIO0 + DMA (62.5 МГц SPI)
- **1.5x скелинг** (160×144 → 240×216) — идеально для квадратных экранов
- **Удобное главное меню с 4 разделами:**
  - `SD ROMS` — выбор игр с MicroSD карты
  - `DEVICE ROMS` — встроенные игры
  - `THEMES` — выбор одной из 4 палитр (стрелками **Влево / Вправо**)
  - `BRIGHTNESS` — регулировка яркости экрана (10–100%) стрелками **Влево / Вправо** с живой шкалой
- **Аппаратный ШИМ подсветки:** плавная регулировка яркости экрана через PWM таймер на GPIO 7
- **Хоткей выхода в меню:** зажатие **SELECT + START** во время игры мгновенно возвращает в меню выбора ROM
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
  <img src="./docs/img/pico_gnuboy_hardware.jpg" alt="RP2040-GNUBoy со звуком I2S MAX98357A" width="380">
  <p><i>RP2040-GNUBoy с подключенным модулем I2S MAX98357A и динамиком</i></p>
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
| **Аудио** | I2S (MAX98357A, 3.2W Class D, PIO1, GP0/GP1/GP2, 22.05 кГц) |
| **SD-карта** | SPI0, 33 МГц, MOSI=GP19, MISO=GP20, CS=GP21, SCK=GP22 |
| **Кнопки** | 8 × GPIO (D-pad + A/B/Start/Select) |
| **USB** | TinyUSB (последовательный порт для отладки) |

---

## 🎮 Управление (PicoGNUBoy-Ultra / Waveshare 1.3 LCD)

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
| `SELECT + START` | Выход обратно в главное меню |

### Главное меню

При старте показывается меню из 4 разделов (`SD ROMS`, `DEVICE ROMS`, `THEMES`, `BRIGHTNESS`):
- **Вверх / Вниз:** навигация по пунктам меню
- **A:** вход в выбранный раздел / запуск игры
- **B:** возврат в главное меню
- **Влево / Вправо:** смена цветовой палитры в `THEMES` и плавная регулировка яркости в `BRIGHTNESS`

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
