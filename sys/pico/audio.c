#include "defs.h"
#include "pcm.h"
#include "rc.h"

#include <string.h>
#include "pico/stdlib.h"
#include "hardware/pwm.h"
#include "hardware/pio.h"
#include "hardware/irq.h"
#include "hardware/clocks.h"
#include "audio_i2s.pio.h"

struct pcm pcm;

// ==============================================================================
// I2S Пины MAX98357A (свободные от GNUBoy):
// Pin 1  (GP0) -> DIN
// Pin 2  (GP1) -> BCLK
// Pin 3  (GND) -> GND
// Pin 4  (GP2) -> LRC (BCLK + 1)
// Pin 40       -> VBUS (+5V)
// ==============================================================================
#define I2S_DATA_PIN 0
#define I2S_BCLK_PIN 1
#define I2S_LRC_PIN  2

#define AUDIO_SAMPLE_RATE 22050
#define BUF_SIZE 512

static int audio_volume = 100;
static byte audio_buffer[BUF_SIZE];
static byte play_buffer[BUF_SIZE];
static uint pwm_slice_num = 0;
static volatile int play_pos = 0;
static volatile int play_len = 0;
static int16_t s_last_s16 = 0;

static PIO g_i2s_pio = pio1;
static uint g_i2s_sm = 0;
static bool g_i2s_initialized = false;

static inline void ensure_i2s_pins(void)
{
    gpio_set_function(I2S_DATA_PIN, GPIO_FUNC_PIO1);
    gpio_set_function(I2S_BCLK_PIN, GPIO_FUNC_PIO1);
    gpio_set_function(I2S_LRC_PIN, GPIO_FUNC_PIO1);
}

rcvar_t pcm_exports[] =
{
    RCV_INT("soundvolume", &audio_volume),
    RCV_END
};

void pcm_set_volume(int volume)
{
    if (volume < 0) volume = 0;
    if (volume > 500) volume = 500;
    audio_volume = volume;
}

// Стартовый звук убран по просьбе пользователя
void play_startup_sound(void)
{
}

static void __not_in_flash_func(pwm_isr)(void)
{
    pwm_clear_irq(pwm_slice_num);

    int16_t s16 = s_last_s16;
    if (play_pos < play_len) {
        int sample = play_buffer[play_pos++];
        int sample_center = sample - 128; // -128 .. +126
        s16 = (int16_t)(sample_center * 50); // 20% громкости (в 2 раза громче)
        s_last_s16 = s16;
    }

    uint32_t word = ((uint32_t)(uint16_t)s16 << 16) | (uint16_t)s16;
    if (!pio_sm_is_tx_fifo_full(g_i2s_pio, g_i2s_sm)) {
        pio_sm_put(g_i2s_pio, g_i2s_sm, word);
    }
}

void pcm_init(void)
{
    pcm.hz = AUDIO_SAMPLE_RATE;
    pcm.buf = audio_buffer;
    pcm.len = BUF_SIZE;
    pcm.pos = 0;
    pcm.stereo = 0;

    if (!g_i2s_initialized) {
        // PIO1 для I2S (PIO0 занят дисплеем ST7789)
        g_i2s_pio = pio1;
        uint offset = pio_add_program(g_i2s_pio, &audio_i2s_program);
        g_i2s_sm = pio_claim_unused_sm(g_i2s_pio, true);

        audio_i2s_program_init(g_i2s_pio, g_i2s_sm, offset, I2S_DATA_PIN, I2S_BCLK_PIN);
        audio_i2s_set_sample_rate(g_i2s_pio, g_i2s_sm, AUDIO_SAMPLE_RATE);
        pio_sm_set_enabled(g_i2s_pio, g_i2s_sm, true);

        // Заполняем FIFO тишиной
        for (int i = 0; i < 8; i++) {
            pio_sm_put(g_i2s_pio, g_i2s_sm, 0);
        }

        // PWM таймер на 22050 Гц для вызова pwm_isr (slice 0)
        pwm_slice_num = 0;
        pwm_clear_irq(pwm_slice_num);
        pwm_set_irq_enabled(pwm_slice_num, true);
        irq_set_exclusive_handler(PWM_IRQ_WRAP, pwm_isr);
        irq_set_enabled(PWM_IRQ_WRAP, true);

        pwm_config config = pwm_get_default_config();
        pwm_config_set_wrap(&config, 254);
        pwm_config_set_clkdiv(&config, (float)clock_get_hz(clk_sys) / (255.0f * AUDIO_SAMPLE_RATE));
        pwm_init(pwm_slice_num, &config, true);

        g_i2s_initialized = true;
    }

    ensure_i2s_pins();
}

void pcm_close(void)
{
    if (g_i2s_initialized) {
        pwm_set_irq_enabled(pwm_slice_num, false);
        irq_set_enabled(PWM_IRQ_WRAP, false);
        pwm_set_enabled(pwm_slice_num, false);
        pio_sm_set_enabled(g_i2s_pio, g_i2s_sm, false);
    }
    memset(&pcm, 0, sizeof pcm);
}

int pcm_submit(void)
{
    if (pcm.pos == 0) return 0;

    ensure_i2s_pins();

    int vol = audio_volume;
    int samples = pcm.pos;
    if (samples > BUF_SIZE) samples = BUF_SIZE;

    for (int i = 0; i < samples; i++) {
        int sample = audio_buffer[i];
        sample = ((sample - 128) * vol / 100) + 128;
        if (sample < 0) sample = 0;
        if (sample > 254) sample = 254;
        play_buffer[i] = (byte)sample;
    }

    play_len = samples;
    play_pos = 0;
    pcm.pos = 0;
    return 1;
}
