// The sound library that Wine loads. Wine has no sound driver for Android, but it has one for
// PulseAudio, which is common on PCs. This library has the PulseAudio functions that Wine's driver
// calls, and plays the sound with Android's AAudio. There is no server behind it, so everything a
// real PulseAudio would do later is already done when a function returns.
//
// Wine's driver holds one lock around almost every call and around the main loop, so only the parts
// shared with Android's audio thread need care here.
//
// If Android refuses to play, the sound is thrown away at the right speed: games wait for their
// sound to be played and would hang otherwise.
#include <aaudio/AAudio.h>
#include <dlfcn.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <memory>
#include <thread>
#include <vector>

#define EXPORT extern "C" __attribute__((visibility("default")))

// ---- What PulseAudio programs expect, as far as Wine uses it

constexpr int CHANNELS_MAX = 32;
constexpr uint32_t INVALID_INDEX = ~0u;

enum Format { U8 = 0, S16LE = 3, FLOAT32LE = 5, S32LE = 7, S24LE = 9, S24_32LE = 11 };

enum Position {
    MONO, FRONT_LEFT, FRONT_RIGHT, FRONT_CENTER, REAR_CENTER, REAR_LEFT, REAR_RIGHT, LFE,
    FRONT_LEFT_OF_CENTER, FRONT_RIGHT_OF_CENTER, SIDE_LEFT, SIDE_RIGHT,
    TOP_CENTER = 44, TOP_FRONT_LEFT, TOP_FRONT_RIGHT, TOP_FRONT_CENTER, TOP_REAR_LEFT, TOP_REAR_RIGHT, TOP_REAR_CENTER,
    POSITION_MAX,
};

enum ContextState { CONTEXT_UNCONNECTED = 0, CONTEXT_READY = 4, CONTEXT_TERMINATED = 6 };
enum StreamState { STREAM_UNCONNECTED = 0, STREAM_READY = 2, STREAM_TERMINATED = 4 };
constexpr int OPERATION_DONE = 1;
constexpr int START_CORKED = 1;
constexpr int ERROR_INVALID = 3, ERROR_NODATA = 14;

struct pa_sample_spec {
    int format;
    uint32_t rate;
    uint8_t channels;
};

struct pa_channel_map {
    uint8_t channels;
    int map[CHANNELS_MAX];
};

struct pa_buffer_attr {
    uint32_t maxlength, tlength, prebuf, minreq, fragsize;
};

struct pa_cvolume {
    uint8_t channels;
    uint32_t values[CHANNELS_MAX];
};

struct pa_sink_info {
    const char* name;
    uint32_t index;
    const char* description;
    pa_sample_spec sample_spec;
    pa_channel_map channel_map;
    uint32_t owner_module;
    pa_cvolume volume;
    int mute;
    uint32_t monitor_source;
    const char* monitor_source_name;
    uint64_t latency;
    const char* driver;
    int flags;
    void* proplist;
    uint64_t configured_latency;
    uint32_t base_volume;
    int state;
    uint32_t n_volume_steps, card, n_ports;
    void* ports;
    void* active_port;
    uint8_t n_formats;
    void* formats;
};

struct pa_operation {};
struct pa_mainloop;
struct pa_context;
struct pa_stream;
using PollFunction = int (*)(pollfd*, unsigned long, int, void*);
using ContextNotice = void (*)(pa_context*, void*);
using StreamNotice = void (*)(pa_stream*, void*);
using StreamSuccess = void (*)(pa_stream*, int, void*);
using SinkInfo = void (*)(pa_context*, const pa_sink_info*, int, void*);
using SourceInfo = void (*)(pa_context*, const void*, int, void*);

struct pa_context {
    int state = CONTEXT_UNCONNECTED;
    ContextNotice changed = nullptr;
    void* changedData = nullptr;
};

struct pa_mainloop {
    std::atomic<bool> quit{false};
    int result = 0;
    PollFunction poll = nullptr;
    void* pollData = nullptr;
};

namespace {

__attribute__((format(printf, 1, 2))) void say(const char* format, ...) {
    char text[256];
    va_list values;
    va_start(values, format);
    vsnprintf(text, sizeof(text), format, values);
    va_end(values);
    fprintf(stderr, "sound: %s\n", text);
}

int64_t now() { // in microseconds
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1'000'000LL + t.tv_nsec / 1000;
}

/** Wakes the main loop, also from Android's audio thread. */
int wakeUp() {
    static const int fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    return fd;
}

void wake() {
    const uint64_t one = 1;
    (void)!write(wakeUp(), &one, sizeof(one));
}

size_t sampleSize(int format) {
    switch (format) {
        case U8: return 1;
        case S16LE: return 2;
        case S24LE: return 3;
        case S32LE: case FLOAT32LE: case S24_32LE: return 4;
        default: return 0;
    }
}

float sample(int format, const uint8_t* at) {
    int32_t whole;
    switch (format) {
        case U8: return (at[0] - 128) / 128.0f;
        case S16LE: {
            int16_t half;
            memcpy(&half, at, 2);
            return half / 32768.0f;
        }
        case S24LE:
            whole = static_cast<int32_t>(uint32_t{at[0]} << 8 | uint32_t{at[1]} << 16 | uint32_t{at[2]} << 24);
            return whole / 2147483648.0f;
        case S24_32LE: {
            uint32_t low;
            memcpy(&low, at, 4);
            return static_cast<int32_t>(low << 8) / 2147483648.0f;
        }
        case S32LE:
            memcpy(&whole, at, 4);
            return whole / 2147483648.0f;
        default: {
            float value;
            memcpy(&value, at, 4);
            return value;
        }
    }
}

struct Gain {
    float left, right;
};

/** How loud a speaker of the game is in the two speakers of a phone. */
Gain gainOf(int position) {
    constexpr float HALF = 0.7071f; // half the power
    switch (position) {
        case FRONT_LEFT: case FRONT_LEFT_OF_CENTER: return {1, 0};
        case FRONT_RIGHT: case FRONT_RIGHT_OF_CENTER: return {0, 1};
        case REAR_LEFT: case SIDE_LEFT: case TOP_FRONT_LEFT: case TOP_REAR_LEFT: return {HALF, 0};
        case REAR_RIGHT: case SIDE_RIGHT: case TOP_FRONT_RIGHT: case TOP_REAR_RIGHT: return {0, HALF};
        case MONO: return {1, 1};
        case LFE: return {0.5f, 0.5f};
        default: return {HALF, HALF};
    }
}

/** Sound on its way from Wine, which writes, to Android's audio thread, which calls [render]. */
class Queue {
public:
    Queue(const pa_sample_spec& spec, const pa_channel_map& map, size_t target)
        : format(spec.format), channels(spec.channels), sampleBytes(sampleSize(spec.format)),
          frameBytes(sampleBytes * channels), data(frameBytes * std::max<size_t>(target / frameBytes * 2, 4096)) {
        for (int i = 0; i < channels; i++) gains[i] = gainOf(map.map[i]);
    }

    size_t waiting() const { return written.load() - std::max(taken.load(), dropped.load()); }

    void write(const uint8_t* from, size_t size) {
        size = std::min(size, data.size() - waiting());
        uint64_t end = written.load();
        size_t at = end % data.size(), first = std::min(size, data.size() - at);
        memcpy(&data[at], from, first);
        memcpy(&data[0], from + first, size - first);
        written.store(end + size);
    }

    void drop() { dropped.store(written.load()); }

    /** Fills [out] with stereo sound. Returns true when the sound has just run out. */
    bool render(float* out, size_t frames) {
        uint64_t start = std::max(taken.load(), dropped.load());
        size_t have = std::min<size_t>(frames, (written.load() - start) / frameBytes);
        for (size_t i = 0; i < have; i++) {
            const uint8_t* at = &data[(start + i * frameBytes) % data.size()];
            float left = 0, right = 0;
            for (int c = 0; c < channels; c++) {
                float value = sample(format, at + c * sampleBytes);
                left += value * gains[c].left;
                right += value * gains[c].right;
            }
            out[2 * i] = std::clamp(left, -1.0f, 1.0f);
            out[2 * i + 1] = std::clamp(right, -1.0f, 1.0f);
        }
        memset(out + 2 * have, 0, (frames - have) * 2 * sizeof(float));
        taken.store(start + have * frameBytes);
        bool ranOut = have < frames && !empty;
        empty = have < frames;
        return ranOut;
    }

private:
    const int format, channels;
    const size_t sampleBytes, frameBytes;
    Gain gains[CHANNELS_MAX];
    std::vector<uint8_t> data; // Always a whole number of frames, so a frame never wraps around.
    std::atomic<uint64_t> written{0}, taken{0}, dropped{0};
    bool empty = true; // Only used by the audio thread.
};

// ---- Android's side

#define AAUDIO_FUNCTIONS(F)                                                                              \
    F(AAudio_createStreamBuilder) F(AAudioStreamBuilder_setFormat) F(AAudioStreamBuilder_setChannelCount) \
    F(AAudioStreamBuilder_setSampleRate) F(AAudioStreamBuilder_setPerformanceMode)                       \
    F(AAudioStreamBuilder_setUsage) F(AAudioStreamBuilder_setDataCallback)                               \
    F(AAudioStreamBuilder_setErrorCallback) F(AAudioStreamBuilder_openStream) F(AAudioStreamBuilder_delete) \
    F(AAudioStream_requestStart) F(AAudioStream_requestStop) F(AAudioStream_close)                       \
    F(AAudioStream_getFramesPerBurst) F(AAudioStream_setBufferSizeInFrames)                              \
    F(AAudioStream_getPerformanceMode) F(AAudio_convertResultToText)

struct {
#define DECLARE(name) decltype(&::name) name;
    AAUDIO_FUNCTIONS(DECLARE)
#undef DECLARE
} aaudio;

/** Loaded by hand: without it there is no sound, but Wine still gets its driver. */
bool loadAAudio() {
    static const bool loaded = [] {
        void* library = dlopen("libaaudio.so", RTLD_NOW);
        if (!library) {
            say("%s", dlerror());
            return false;
        }
#define LOAD(name)                                                                   \
    if (!(aaudio.name = reinterpret_cast<decltype(aaudio.name)>(dlsym(library, #name)))) { \
        say("no " #name);                                                            \
        return false;                                                                \
    }
        AAUDIO_FUNCTIONS(LOAD)
#undef LOAD
        return true;
    }();
    return loaded;
}

/** A whole number that the app gives to the game, see PlayOptions.kt. */
int option(const char* name, int usual, int lowest, int highest) {
    const char* text = getenv(name);
    return text && *text ? std::clamp(atoi(text), lowest, highest) : usual;
}

/** What samples are multiplied by. The ear hears half the percent as about half as loud when it is squared. */
float loudness() {
    static const float value = [] {
        float part = static_cast<float>(option("ANDROPC_VOLUME", 100, 0, 100)) / 100;
        return part * part;
    }();
    return value;
}

/** Threads started meanwhile get no signals, which Wine would take for its own. */
class SignalsBlocked {
public:
    SignalsBlocked() {
        sigset_t all;
        sigfillset(&all);
        pthread_sigmask(SIG_BLOCK, &all, &before);
    }
    ~SignalsBlocked() { pthread_sigmask(SIG_SETMASK, &before, nullptr); }

private:
    sigset_t before;
};

} // namespace

struct pa_stream {
    pa_sample_spec spec;
    pa_channel_map map;
    pa_buffer_attr attr{};
    int state = STREAM_UNCONNECTED;
    bool records = false;
    StreamNotice changed = nullptr, ranOut = nullptr;
    void* changedData = nullptr;
    void* ranOutData = nullptr;

    std::unique_ptr<Queue> queue;
    AAudioStream* output = nullptr;
    std::thread silence;
    std::atomic<bool> silent{false};

    // Shared with the audio thread.
    std::atomic<bool> playing{false}, lost{false}, empty{false};
    std::atomic<int64_t> frames{0}, renderedAt{0}, renderedFrames{0};

    int64_t timeBefore = 0, timeShown = 0; // Microseconds until the last change of speed, and the last answer.
    int64_t recordStart = 0;               // For recording, which only gives silence.
    uint64_t recordTaken = 0;

    size_t frameBytes() const { return sampleSize(spec.format) * spec.channels; }

    void render(float* out, int32_t count) {
        if (!playing.load()) {
            memset(out, 0, count * 2 * sizeof(float));
            return;
        }
        if (queue->render(out, count)) {
            empty.store(true);
            wake();
        }
        if (float part = loudness(); part != 1) {
            for (int32_t i = 0; i < count * 2; i++) out[i] *= part;
        }
        frames.fetch_add(count);
        renderedFrames.store(count);
        renderedAt.store(now());
    }

    /** How long the stream has been playing. Android asks for sound in blocks; between two the clock runs on. */
    int64_t time() {
        int64_t rate = spec.rate, value;
        if (records) {
            value = recordStart ? now() - recordStart : 0;
        } else {
            value = timeBefore + frames.load() * 1'000'000 / rate;
            if (playing.load() && renderedAt.load()) {
                value += std::clamp<int64_t>(now() - renderedAt.load(), 0, renderedFrames.load() * 1'000'000 / rate);
            }
        }
        timeShown = std::max(timeShown, value);
        return timeShown;
    }

    void open() {
        SignalsBlocked blocked;
        lost.store(false);
        if (openAAudio(AAUDIO_PERFORMANCE_MODE_LOW_LATENCY) || openAAudio(AAUDIO_PERFORMANCE_MODE_NONE)) return;
        say("Android plays nothing, the game goes on without sound");
        silent.store(true);
        silence = std::thread([this] {
            constexpr int64_t STEP = 10'000;
            std::vector<float> nowhere(spec.rate / 100 * 2);
            for (int64_t next = now(); silent.load(); next += STEP) {
                if (int64_t wait = next - now(); wait > 0) usleep(wait);
                render(nowhere.data(), static_cast<int32_t>(nowhere.size() / 2));
            }
        });
    }

    void close() {
        if (output) {
            aaudio.AAudioStream_requestStop(output);
            aaudio.AAudioStream_close(output);
            output = nullptr;
        }
        if (silence.joinable()) {
            silent.store(false);
            silence.join();
        }
    }

    bool isOpen() const { return output || silence.joinable(); }

private:
    bool openAAudio(aaudio_performance_mode_t mode) {
        AAudioStreamBuilder* builder;
        if (!loadAAudio() || aaudio.AAudio_createStreamBuilder(&builder) != AAUDIO_OK) return false;
        aaudio.AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
        aaudio.AAudioStreamBuilder_setChannelCount(builder, 2);
        aaudio.AAudioStreamBuilder_setSampleRate(builder, static_cast<int32_t>(spec.rate));
        aaudio.AAudioStreamBuilder_setPerformanceMode(builder, mode);
        aaudio.AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
        aaudio.AAudioStreamBuilder_setDataCallback(builder, [](AAudioStream*, void* self, void* out, int32_t count) {
            static_cast<pa_stream*>(self)->render(static_cast<float*>(out), count);
            return static_cast<aaudio_data_callback_result_t>(AAUDIO_CALLBACK_RESULT_CONTINUE);
        }, this);
        // Android ends a stream when, for example, headphones are plugged in. The main loop opens a new one.
        aaudio.AAudioStreamBuilder_setErrorCallback(builder, [](AAudioStream*, void* self, aaudio_result_t) {
            static_cast<pa_stream*>(self)->lost.store(true);
            wake();
        }, this);
        aaudio_result_t result = aaudio.AAudioStreamBuilder_openStream(builder, &output);
        aaudio.AAudioStreamBuilder_delete(builder);
        if (result == AAUDIO_OK) {
            // Usually room for 20 ms, because games keep the processor busy.
            int32_t burst = std::max(aaudio.AAudioStream_getFramesPerBurst(output), 1);
            int32_t room = static_cast<int32_t>(spec.rate) * option("ANDROPC_SOUND_DELAY", 20, 5, 200) / 1000;
            int32_t bursts = std::max(room / burst + 1, 2);
            aaudio.AAudioStream_setBufferSizeInFrames(output, burst * bursts);
            result = aaudio.AAudioStream_requestStart(output);
            if (result == AAUDIO_OK) {
                bool fast = aaudio.AAudioStream_getPerformanceMode(output) == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY;
                say("playing %u Hz, %d channels, format %d, blocks of %d%s",
                    spec.rate, spec.channels, spec.format, burst, fast ? ", fast" : "");
                return true;
            }
            aaudio.AAudioStream_close(output);
        }
        output = nullptr;
        say("AAudio: %s", aaudio.AAudio_convertResultToText(result));
        return false;
    }
};

namespace {

std::vector<pa_stream*> streams; // Guarded by Wine's lock.
pa_operation done;

pa_operation* finished(pa_stream* s, StreamSuccess call, void* data) {
    if (call) call(s, 1, data);
    return &done;
}

void change(pa_stream* s, int state) {
    s->state = state;
    if (s->changed) s->changed(s, s->changedData);
}

void change(pa_context* c, int state) {
    c->state = state;
    if (c->changed) c->changed(c, c->changedData);
}

/** What the audio thread left for a thread that Wine knows. */
void catchUp() {
    for (pa_stream* s : streams) {
        if (s->lost.exchange(false) && s->output) {
            s->close();
            s->open();
        }
        if (s->empty.exchange(false) && s->ranOut) s->ranOut(s, s->ranOutData);
    }
}

int connect(pa_stream* s, const pa_buffer_attr* wanted, int flags, bool records) {
    const uint32_t frame = static_cast<uint32_t>(s->frameBytes());
    const uint32_t period = s->spec.rate / 100 * frame; // 10 ms
    auto pick = [&](uint32_t value, uint32_t least, uint32_t usual) {
        if (value == ~0u) value = usual;
        return std::max(value - value % frame, least);
    };
    pa_buffer_attr asked = wanted ? *wanted : pa_buffer_attr{~0u, ~0u, ~0u, ~0u, ~0u};
    s->records = records;
    s->attr.minreq = pick(asked.minreq, period, period);
    s->attr.fragsize = pick(asked.fragsize, period, period);
    s->attr.tlength = pick(asked.tlength, 5 * period, 5 * period);
    s->attr.maxlength = pick(asked.maxlength, s->attr.tlength, 100 * period);
    s->attr.prebuf = frame;
    if (!records) s->queue = std::make_unique<Queue>(s->spec, s->map, s->attr.tlength);
    streams.push_back(s);
    change(s, STREAM_READY);
    if (!(flags & START_CORKED)) {
        s->playing.store(true);
        if (records) s->recordStart = now(); else s->open();
    }
    return 0;
}

} // namespace

// ---- PulseAudio's functions

EXPORT size_t pa_sample_size_of_format(int format) { return sampleSize(format); }

EXPORT size_t pa_frame_size(const pa_sample_spec* spec) { return sampleSize(spec->format) * spec->channels; }

EXPORT uint64_t pa_bytes_to_usec(uint64_t length, const pa_sample_spec* spec) {
    return length / pa_frame_size(spec) * 1'000'000 / spec->rate;
}

EXPORT pa_channel_map* pa_channel_map_init(pa_channel_map* map) {
    map->channels = 0;
    std::fill(std::begin(map->map), std::end(map->map), -1);
    return map;
}

EXPORT pa_channel_map* pa_channel_map_init_auto(pa_channel_map* map, unsigned channels, int) {
    static const int order[] = {FRONT_LEFT, FRONT_RIGHT, REAR_LEFT, REAR_RIGHT, FRONT_CENTER, LFE, SIDE_LEFT, SIDE_RIGHT};
    pa_channel_map_init(map);
    if (channels == 0 || channels > std::size(order)) return nullptr;
    map->channels = static_cast<uint8_t>(channels);
    std::copy_n(order, channels, map->map);
    if (channels == 1) map->map[0] = MONO;
    return map;
}

EXPORT int pa_channel_map_valid(const pa_channel_map* map) {
    return map->channels > 0 && map->channels <= CHANNELS_MAX &&
        std::all_of(map->map, map->map + map->channels, [](int p) { return p >= 0 && p < POSITION_MAX; });
}

EXPORT const char* pa_channel_position_to_string(int) { return "speaker"; }

EXPORT const char* pa_strerror(int) { return "sound error"; }

EXPORT const char* pa_proplist_gets(const void*, const char*) { return nullptr; }

EXPORT int pa_operation_get_state(const pa_operation*) { return OPERATION_DONE; }

EXPORT void pa_operation_unref(pa_operation*) {}

EXPORT pa_mainloop* pa_mainloop_new() { return new pa_mainloop; }

EXPORT void pa_mainloop_free(pa_mainloop* loop) { delete loop; }

EXPORT void* pa_mainloop_get_api(pa_mainloop* loop) { return loop; }

EXPORT void pa_mainloop_set_poll_func(pa_mainloop* loop, PollFunction function, void* data) {
    loop->poll = function;
    loop->pollData = data;
}

EXPORT int pa_mainloop_iterate(pa_mainloop* loop, int, int* result) {
    if (result) *result = loop->result;
    return loop->quit.load() ? -2 : 0;
}

EXPORT int pa_mainloop_run(pa_mainloop* loop, int* result) {
    while (!loop->quit.load()) {
        pollfd wait{wakeUp(), POLLIN, 0};
        // Wine's function gives up its lock while it waits.
        if (loop->poll) loop->poll(&wait, 1, -1, loop->pollData); else poll(&wait, 1, -1);
        uint64_t count;
        (void)!read(wakeUp(), &count, sizeof(count));
        catchUp();
    }
    if (result) *result = loop->result;
    return 1;
}

EXPORT void pa_mainloop_quit(pa_mainloop* loop, int result) {
    loop->result = result;
    loop->quit.store(true);
    wake();
}

EXPORT pa_context* pa_context_new(void*, const char*) { return new pa_context; }

EXPORT void pa_context_unref(pa_context* c) { delete c; }

EXPORT void pa_context_set_state_callback(pa_context* c, ContextNotice call, void* data) {
    c->changed = call;
    c->changedData = data;
}

EXPORT int pa_context_connect(pa_context* c, const char*, int, const void*) {
    change(c, CONTEXT_READY);
    return 0;
}

EXPORT void pa_context_disconnect(pa_context* c) { change(c, CONTEXT_TERMINATED); }

EXPORT int pa_context_get_state(const pa_context* c) { return c->state; }

EXPORT int pa_context_errno(const pa_context*) { return ERROR_INVALID; }

EXPORT const char* pa_context_get_server(const pa_context*) { return "Android"; }

EXPORT uint32_t pa_context_get_protocol_version(const pa_context*) { return 35; }

EXPORT uint32_t pa_context_get_server_protocol_version(const pa_context*) { return 35; }

EXPORT pa_operation* pa_context_get_sink_info_by_name(pa_context* c, const char*, SinkInfo call, void* data) {
    pa_sink_info info{};
    info.name = "android";
    info.description = "Phone Speakers";
    info.sample_spec = {FLOAT32LE, 48000, 2};
    pa_channel_map_init_auto(&info.channel_map, 2, 0);
    info.owner_module = info.monitor_source = info.card = INVALID_INDEX;
    call(c, &info, 0, data);
    call(c, nullptr, 1, data);
    return &done;
}

EXPORT pa_operation* pa_context_get_sink_info_list(pa_context* c, SinkInfo call, void* data) {
    return pa_context_get_sink_info_by_name(c, nullptr, call, data);
}

EXPORT pa_operation* pa_context_get_source_info_list(pa_context* c, SourceInfo call, void* data) {
    call(c, nullptr, 1, data);
    return &done;
}

EXPORT pa_stream* pa_stream_new(pa_context*, const char*, const pa_sample_spec* spec, const pa_channel_map* map) {
    if (!sampleSize(spec->format) || spec->rate < 100 || !pa_channel_map_valid(map) || map->channels != spec->channels) return nullptr;
    auto* s = new pa_stream;
    s->spec = *spec;
    s->map = *map;
    return s;
}

EXPORT int pa_stream_connect_playback(pa_stream* s, const char*, const pa_buffer_attr* attr, int flags, const void*, pa_stream*) {
    return connect(s, attr, flags, false);
}

EXPORT int pa_stream_connect_record(pa_stream* s, const char*, const pa_buffer_attr* attr, int flags) {
    return connect(s, attr, flags, true);
}

EXPORT int pa_stream_disconnect(pa_stream* s) {
    s->playing.store(false);
    s->close();
    streams.erase(std::remove(streams.begin(), streams.end(), s), streams.end());
    change(s, STREAM_TERMINATED);
    return 0;
}

EXPORT void pa_stream_unref(pa_stream* s) {
    s->changed = nullptr;
    if (s->state == STREAM_READY) pa_stream_disconnect(s);
    delete s;
}

EXPORT int pa_stream_get_state(const pa_stream* s) { return s->state; }

EXPORT const pa_buffer_attr* pa_stream_get_buffer_attr(pa_stream* s) { return &s->attr; }

EXPORT const pa_sample_spec* pa_stream_get_sample_spec(pa_stream* s) { return &s->spec; }

EXPORT const pa_channel_map* pa_stream_get_channel_map(pa_stream* s) { return &s->map; }

EXPORT void pa_stream_set_state_callback(pa_stream* s, StreamNotice call, void* data) {
    s->changed = call;
    s->changedData = data;
}

EXPORT void pa_stream_set_underflow_callback(pa_stream* s, StreamNotice call, void* data) {
    s->ranOut = call;
    s->ranOutData = data;
}

// These only tell Wine about things that never happen here, or that it just writes in its log.
EXPORT void pa_stream_set_started_callback(pa_stream*, StreamNotice, void*) {}
EXPORT void pa_stream_set_moved_callback(pa_stream*, StreamNotice, void*) {}
EXPORT void pa_stream_set_buffer_attr_callback(pa_stream*, StreamNotice, void*) {}

EXPORT int pa_stream_is_corked(const pa_stream* s) { return !s->playing.load(); }

EXPORT pa_operation* pa_stream_cork(pa_stream* s, int cork, StreamSuccess call, void* data) {
    if (!cork && !s->playing.load()) {
        if (s->records) {
            s->recordStart = now();
            s->recordTaken = 0;
        }
        s->renderedAt.store(0);
        s->playing.store(true);
        if (!s->records && !s->isOpen()) s->open();
    } else if (cork) {
        s->time(); // Remembers the time, which now stands still.
        s->playing.store(false);
    }
    return finished(s, call, data);
}

EXPORT pa_operation* pa_stream_flush(pa_stream* s, StreamSuccess call, void* data) {
    if (s->queue) s->queue->drop();
    return finished(s, call, data);
}

EXPORT pa_operation* pa_stream_update_timing_info(pa_stream* s, StreamSuccess call, void* data) { return finished(s, call, data); }

EXPORT int pa_stream_get_time(pa_stream* s, uint64_t* time) {
    if (s->state != STREAM_READY) return -ERROR_NODATA;
    *time = static_cast<uint64_t>(s->time());
    return 0;
}

EXPORT pa_operation* pa_stream_update_sample_rate(pa_stream* s, uint32_t rate, StreamSuccess call, void* data) {
    if (rate < 100) return nullptr;
    bool open = s->isOpen();
    s->close();
    s->timeBefore = s->time();
    s->frames.store(0);
    s->renderedAt.store(0);
    s->spec.rate = rate;
    if (open) s->open();
    return finished(s, call, data);
}

EXPORT size_t pa_stream_writable_size(const pa_stream* s) {
    if (!s->queue) return 0;
    size_t waiting = s->queue->waiting();
    return waiting < s->attr.tlength ? s->attr.tlength - waiting : 0;
}

EXPORT int pa_stream_write(pa_stream* s, const void* data, size_t size, void (*release)(void*), int64_t, int) {
    if (!s->queue) return -ERROR_INVALID;
    if (size) s->queue->write(static_cast<const uint8_t*>(data), size);
    if (release) release(const_cast<void*>(data));
    return 0;
}

EXPORT size_t pa_stream_readable_size(const pa_stream* s) {
    if (!s->records || !s->playing.load()) return 0;
    uint64_t all = static_cast<uint64_t>(now() - s->recordStart) * s->spec.rate / 1'000'000 * s->frameBytes();
    return all - s->recordTaken;
}

/** Gives a hole of the right length, which Wine fills with silence. */
EXPORT int pa_stream_peek(pa_stream* s, const void** data, size_t* size) {
    *data = nullptr;
    *size = std::min<size_t>(pa_stream_readable_size(s), s->attr.fragsize);
    return 0;
}

EXPORT int pa_stream_drop(pa_stream* s) {
    s->recordTaken += std::min<size_t>(pa_stream_readable_size(s), s->attr.fragsize);
    return 0;
}
