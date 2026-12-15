// Boots a generated MSX1 system ROM through fMSX's libretro API and checks
// video, audio and save states. fMSX needs the machine's BIOS from the system
// directory, so the test writes its own 32 KiB MSX.ROM there: real BIOS images
// are not redistributable.
#include <libfmsx/libretro.h>

#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void fail(int code, const char *what) {
    fprintf(stderr, "smoke: %s\n", what);
    exit(code);
}

#define BIOS_SIZE 0x8000
static uint8_t bios[BIOS_SIZE];

// The program maps RAM (slot 3-2) at $C000, sets the VDP backdrop to dark blue
// with the display on, starts PSG tone A at about 440 Hz, then counts at $C000
// forever. It stays clear of $00E1-$00F5, where fMSX patches the tape routines.
static void build_bios(void) {
    static const uint8_t reset[] = {0xF3, 0xC3, 0x00, 0x02};  // di; jp $0200
    memcpy(bios, reset, sizeof reset);
    static const uint8_t program[] = {
        0x3E, 0x82, 0xD3, 0xAB,        // PPI mode: port A (slot select) is an output
        0x3E, 0xC0, 0xD3, 0xA8,        // page 3 = primary slot 3
        0x3E, 0x80, 0x32, 0xFF, 0xFF,  // slot 3, page 3 = secondary slot 2 (RAM)
        0x31, 0x00, 0xF0,              // ld sp,$F000
        0x3E, 0x00, 0xD3, 0x99, 0x3E, 0x80, 0xD3, 0x99,  // VDP R0 = 0
        0x3E, 0x40, 0xD3, 0x99, 0x3E, 0x81, 0xD3, 0x99,  // VDP R1 = display on, graphic 1
        0x3E, 0x04, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99,  // VDP R7 = backdrop 4 (dark blue)
        0x3E, 0x00, 0xD3, 0xA0, 0x3E, 0xFE, 0xD3, 0xA1,  // PSG R0 = $FE: tone A period 254
        0x3E, 0x01, 0xD3, 0xA0, 0x3E, 0x00, 0xD3, 0xA1,  // PSG R1 = 0
        0x3E, 0x07, 0xD3, 0xA0, 0x3E, 0xBE, 0xD3, 0xA1,  // PSG R7 = tone A only
        0x3E, 0x08, 0xD3, 0xA0, 0x3E, 0x0F, 0xD3, 0xA1,  // PSG R8 = volume 15
        0x21, 0x00, 0xC0,              // ld hl,$C000
        0x34,                          // loop: inc (hl)
        0x18, 0xFD,                    // jr loop
    };
    memcpy(&bios[0x200], program, sizeof program);
}

static char system_dir[] = "/tmp/fmsx-smoke-XXXXXX";

static uint16_t *frame_pixels;
static unsigned frame_width, frame_height;
static size_t frame_samples;
static int16_t sample_min, sample_max, right_min, right_max;
static bool frame_delivered;

static void video(const void *data, unsigned width, unsigned height, size_t pitch) {
    if (!data) fail(5, "the engine sent a duplicate frame it was not offered");
    if (width < 256 || height < 192 || pitch < width * 2) fail(5, "the frame is too small");
    free(frame_pixels);
    frame_pixels = malloc((size_t)width * height * 2);
    frame_width = width;
    frame_height = height;
    for (unsigned y = 0; y < height; y++)
        memcpy(&frame_pixels[y * width], (const uint8_t *)data + y * pitch, width * 2);
    frame_delivered = true;
}

// The left channel of the last 60 checked frames, for the tone's frequency.
static int16_t *tone;
static size_t tone_count, tone_capacity;

static void audio_sample(int16_t left, int16_t right) {
    frame_samples++;
    if (tone && tone_count < tone_capacity) tone[tone_count++] = left;
    if (left < sample_min) sample_min = left;
    if (left > sample_max) sample_max = left;
    if (right < right_min) right_min = right;
    if (right > right_max) right_max = right;
}

static size_t audio_batch(const int16_t *data, size_t frames) {
    for (size_t i = 0; i < frames; i++) audio_sample(data[2 * i], data[2 * i + 1]);
    return frames;
}

static void input_poll(void) {}
static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id) {
    (void)port; (void)device; (void)index; (void)id;
    return 0;
}

static void log_printf(enum retro_log_level level, const char *format, ...) {
    if (level < RETRO_LOG_WARN) return;
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
}

static bool environment(unsigned command, void *data) {
    switch (command) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = system_dir;
        return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback *)data)->log = log_printf;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *variable = data;
        if (strcmp(variable->key, "fmsx_mode") != 0) return false;
        variable->value = "MSX1";
        return true;
    }
    default:
        return false;
    }
}

static void run_frame(void) {
    frame_samples = 0;
    sample_min = sample_max = right_min = right_max = 0;
    frame_delivered = false;
    retro_run();
    if (!frame_delivered) fail(5, "retro_run sent no frame");
}

typedef struct {
    uint16_t *pixels;
    uint8_t *ram;
} Snapshot;

int main(void) {
    build_bios();
    if (!mkdtemp(system_dir)) fail(1, "cannot create the system directory");
    char bios_path[sizeof system_dir + 16];
    snprintf(bios_path, sizeof bios_path, "%s/MSX.ROM", system_dir);
    FILE *file = fopen(bios_path, "wb");
    if (!file || fwrite(bios, 1, BIOS_SIZE, file) != BIOS_SIZE) fail(1, "cannot write MSX.ROM");
    fclose(file);

    retro_set_environment(environment);
    retro_set_video_refresh(video);
    retro_set_audio_sample(audio_sample);
    retro_set_audio_sample_batch(audio_batch);
    retro_set_input_poll(input_poll);
    retro_set_input_state(input_state);
    retro_init();
    if (!retro_load_game(NULL)) fail(3, "retro_load_game failed");
    unlink(bios_path);
    rmdir(system_dir);

    struct retro_system_av_info av;
    retro_get_system_av_info(&av);
    const double rate = av.timing.sample_rate;
    if (!isfinite(rate) || rate < 8000 || rate > 192000) fail(3, "invalid sample rate");
    if (!isfinite(av.timing.fps) || av.timing.fps < 49 || av.timing.fps > 61) fail(3, "invalid frame rate");

    // fMSX skips drawing the very first frame (its frame-skip counter starts
    // at zero), so run one frame before demanding a picture every frame.
    retro_run();
    tone_capacity = (size_t)(rate * 2);
    tone = malloc(tone_capacity * sizeof *tone);
    if (!tone) fail(1, "out of memory");
    size_t total = 0;
    for (int i = 0; i < 60; i++) {
        run_frame();
        total += frame_samples;
    }
    // Every pattern is colour 0 (transparent), so the whole picture shows the
    // backdrop, MSX colour 4: dark blue.
    const uint16_t backdrop = frame_pixels[0];
    for (unsigned i = 0; i < frame_width * frame_height; i++)
        if (frame_pixels[i] != backdrop) fail(5, "the picture is not one colour");
    const unsigned red = backdrop >> 11, green = (backdrop >> 6) & 0x1F, blue = backdrop & 0x1F;
    if (blue < 16 || red >= blue || green >= blue) fail(5, "the backdrop is not blue");
    const double seconds = 60.0 / av.timing.fps;
    if (total < rate * seconds * 0.97 || total > rate * seconds * 1.03) fail(6, "60 frames do not match the sample rate");
    if (sample_max - sample_min < 1000 || right_max - right_min < 1000) fail(7, "PSG tone A is silent");
    // Tone period 254 gives 3579545 / 32 / 254 = 440 Hz. Count rising crossings
    // of the mean, so a constant level or broadband noise fails.
    double mean = 0;
    for (size_t i = 0; i < tone_count; i++) mean += tone[i];
    mean /= (double)tone_count;
    size_t rising = 0;
    for (size_t i = 1; i < tone_count; i++)
        if (tone[i - 1] < mean && tone[i] >= mean) rising++;
    const double hertz = rising * rate / (double)tone_count;
    if (tone_count < rate || !(hertz >= 420 && hertz <= 460)) fail(7, "PSG tone A is not about 440 Hz");
    free(tone);
    tone = NULL;

    uint8_t *ram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
    const size_t ram_size = retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
    if (!ram || ram_size < 0x10000) fail(8, "no RAM");

    // A state saved now must replay the next frames' video and RAM exactly.
    const size_t state_size = retro_serialize_size();
    void *state = malloc(state_size);
    if (!state || !state_size || !retro_serialize(state, state_size)) fail(8, "retro_serialize failed");
    uint8_t *saved_ram = malloc(ram_size);
    memcpy(saved_ram, ram, ram_size);
    const size_t pixels = (size_t)frame_width * frame_height;
    Snapshot expected[10];
    bool counted = false;
    for (int i = 0; i < 10; i++) {
        run_frame();
        if ((size_t)frame_width * frame_height != pixels) fail(12, "the frame size changed");
        expected[i].pixels = malloc(pixels * 2);
        expected[i].ram = malloc(ram_size);
        memcpy(expected[i].pixels, frame_pixels, pixels * 2);
        memcpy(expected[i].ram, ram, ram_size);
        // fMSX maps RAM segment 0 at $C000, so the counter is the first byte.
        counted |= expected[i].ram[0] != saved_ram[0];
    }
    if (!counted) fail(14, "the program's counter at $C000 never changed");
    for (size_t i = 0; i < ram_size; i++) ram[i] = ~saved_ram[i];
    if (!retro_unserialize(state, state_size)) fail(9, "retro_unserialize failed");
    if (memcmp(ram, saved_ram, ram_size) != 0) fail(11, "loading the state did not restore RAM");
    for (int i = 0; i < 10; i++) {
        run_frame();
        if ((size_t)frame_width * frame_height != pixels) fail(12, "replayed frame size differs");
        if (memcmp(frame_pixels, expected[i].pixels, pixels * 2) != 0) fail(12, "replayed video differs");
        if (memcmp(ram, expected[i].ram, ram_size) != 0) fail(13, "replayed RAM differs");
    }

    retro_unload_game();
    retro_deinit();
    puts("smoke: ok");
    return 0;
}
