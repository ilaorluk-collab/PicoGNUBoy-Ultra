#include "defs.h"
#include "pcm.h"
#include "rc.h"

#include <string.h>
#include "pico/stdlib.h"
#include "hardware/pwm.h"
#include "hardware/irq.h"
#include "hardware/clocks.h"

struct pcm pcm;

#ifndef BUZZER_PIN
#define BUZZER_PIN 0
#endif

#ifndef AUDIO_PIN
#define AUDIO_PIN 0
#endif

#define AUDIO_SAMPLE_RATE 22050
#define BUF_SIZE 512

static int audio_volume = 300;
static byte audio_buffer[BUF_SIZE];
static byte play_buffer[BUF_SIZE];
static uint pwm_slice_num;
static volatile int play_pos = 0;
static volatile int play_len = 0;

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

static void buzzer_tone(uint freq, uint duration_ms)
{
    if (freq == 0) {
        sleep_ms(duration_ms);
        return;
    }
    
    uint32_t period_us = 1000000 / freq;
    uint32_t cycles = (duration_ms * 1000) / period_us;
    
    for (uint32_t i = 0; i < cycles; i++) {
        pwm_set_gpio_level(BUZZER_PIN, 192);
        sleep_us(period_us / 2);
        pwm_set_gpio_level(BUZZER_PIN, 64);
        sleep_us(period_us / 2);
    }
}

void play_startup_sound(void)
{
    gpio_set_function(BUZZER_PIN, GPIO_FUNC_PWM);
    uint slice = pwm_gpio_to_slice_num(BUZZER_PIN);
    pwm_set_wrap(slice, 255);
    pwm_set_clkdiv(slice, 1.0f);
    pwm_set_enabled(slice, true);
    
    buzzer_tone(523, 100);
    buzzer_tone(659, 100);
    buzzer_tone(784, 150);
    
    pwm_set_gpio_level(BUZZER_PIN, 128);
    pwm_set_enabled(slice, false);
    gpio_set_function(BUZZER_PIN, GPIO_FUNC_SIO);
    gpio_set_dir(BUZZER_PIN, GPIO_IN);
}

void pwm_isr()
{
    pwm_clear_irq(pwm_slice_num);
    
    if (play_pos < play_len) {
        pwm_set_gpio_level(AUDIO_PIN, play_buffer[play_pos++]);
    } else {
        pwm_set_gpio_level(AUDIO_PIN, 128);
    }
}

void pcm_init()
{
    pcm.hz = AUDIO_SAMPLE_RATE;
    pcm.buf = audio_buffer;
    pcm.len = BUF_SIZE;
    pcm.pos = 0;
    pcm.stereo = 0;
    
    gpio_set_function(AUDIO_PIN, GPIO_FUNC_PWM);
    pwm_slice_num = pwm_gpio_to_slice_num(AUDIO_PIN);
    
    pwm_clear_irq(pwm_slice_num);
    pwm_set_irq_enabled(pwm_slice_num, true);
    irq_set_exclusive_handler(PWM_IRQ_WRAP, pwm_isr);
    irq_set_enabled(PWM_IRQ_WRAP, true);
    
    pwm_config config = pwm_get_default_config();
    pwm_config_set_wrap(&config, 254);
    pwm_config_set_clkdiv(&config, (float)clock_get_hz(clk_sys) / (255.0f * AUDIO_SAMPLE_RATE));
    pwm_init(pwm_slice_num, &config, true);
    pwm_set_gpio_level(AUDIO_PIN, 128);
}

void pcm_close()
{
    pwm_set_irq_enabled(pwm_slice_num, false);
    irq_set_enabled(PWM_IRQ_WRAP, false);
    pwm_set_enabled(pwm_slice_num, false);
    gpio_set_function(AUDIO_PIN, GPIO_FUNC_SIO);
    gpio_set_dir(AUDIO_PIN, GPIO_IN);
    memset(&pcm, 0, sizeof pcm);
}

int pcm_submit()
{
    if (pcm.pos == 0) return 0;
    
    int vol = audio_volume;
    int samples = pcm.pos;
    if (samples > BUF_SIZE) samples = BUF_SIZE;
    
    for (int i = 0; i < samples; i++) {
        int sample = audio_buffer[i];
        sample = ((sample - 128) * vol / 100) + 128;
        if (sample < 0) sample = 0;
        if (sample > 254) sample = 254;
        play_buffer[i] = sample;
    }
    
    play_len = samples;
    play_pos = 0;
    pcm.pos = 0;
    return 1;
}
