#include "output_engine.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include "../native_async_log.h"
#include "../diagnostics/monotonic_clock.h"
#include <cinttypes>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <utility>

namespace kt::audio {
namespace {
using kt::diagnostics::MonotonicMicroseconds;
constexpr long kDeviceFailure = -1;
constexpr long kInvalidArgument = -2;
std::atomic<std::uint64_t> next_id{1};

// The producer only submits whole packets. Leave room for the next packet
// even when SDL consumes a fraction of one (e.g. a 44.1 kHz device).
constexpr unsigned Capacity(unsigned packet, unsigned period) {
    return period + std::max(period, packet);
}
static_assert(Capacity(256, 512) == 1024);
static_assert(Capacity(2048, 512) == 2560);
}

struct Port {
    Configuration configuration{};
    unsigned output_channels{}, offset{}, queued{};
    bool downmix{};
    std::array<int, 8> volume;
    std::deque<std::vector<float>> packets;
    std::vector<float> scratch;
    std::mutex mutex;
    std::condition_variable changed;
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> stream{nullptr, SDL_DestroyAudioStream};
    Snapshot status;
    std::uint64_t last_callback{}, last_report{}, missing_frames{};
    unsigned drainers{};
    bool playing{};
};

namespace {
void SDLCALL Supply(void* userdata, SDL_AudioStream* stream, int additional, int) {
    auto& port = *static_cast<Port*>(userdata);
    std::lock_guard lock(port.mutex);
    auto& status = port.status;
    if (status.closed || status.failure || additional <= 0) return;
    const auto now = MonotonicMicroseconds();
    if (port.last_callback)
        status.max_pump_gap_us = std::max(status.max_pump_gap_us, now - port.last_callback);
    port.last_callback = now;
    status.consumed_frames = status.written_frames;
    unsigned wanted = static_cast<unsigned>(additional) / (sizeof(float) * port.output_channels);
    // A change of default output device can change the request size.
    // Adapt to ordinary audio periods, never allocate for an unbounded request.
    if (wanted <= 4096)
        status.device_capacity = std::max(status.device_capacity, Capacity(port.configuration.frames, wanted));
    if (!port.playing && !port.drainers && port.queued < wanted && wanted <= 4096) {
        status.padding = 0;
        port.changed.notify_all();
        return;
    }
    while (wanted && !port.packets.empty()) {
        const auto frames = std::min(wanted, port.configuration.frames - port.offset);
        ApplyGain(port.scratch.data(), port.packets.front(), port.offset, frames, port.configuration, port.volume, port.downmix);
        if (!SDL_PutAudioStreamData(stream, port.scratch.data(), static_cast<int>(frames * sizeof(float) * port.output_channels))) {
            status.failure = kDeviceFailure;
            break;
        }
        port.offset += frames;
        port.queued -= frames;
        status.written_frames += frames;
        wanted -= frames;
        if (port.offset == port.configuration.frames) { port.packets.pop_front(); port.offset = 0; }
    }
    status.pending = port.queued != 0;
    status.padding = static_cast<unsigned>(status.written_frames - status.consumed_frames);
    if (status.padding) port.playing = true;
    if (wanted && port.playing && !port.drainers && !status.failure) {
        port.missing_frames += wanted;
        ++status.underruns;
        status.last_underrun_clock_us = now;
    }
    port.changed.notify_all();
}
}

struct OutputEngine::Implementation {
    std::mutex mutex;
    bool initialized = SDL_InitSubSystem(SDL_INIT_AUDIO), stopped{};
    SDL_AudioDeviceID device = initialized ? SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr) : 0;
    std::vector<std::shared_ptr<Port>> ports;
};

OutputEngine::OutputEngine() : impl_(std::make_unique<Implementation>()) {}
OutputEngine::~OutputEngine() { Stop(); }
long OutputEngine::ReadyResult() const {
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped) return kOutputAborted;
    return impl_->device ? 0 : kDeviceFailure;
}

std::shared_ptr<Port> OutputEngine::Open(Configuration config, long& result) {
    if (!config.frames || config.frames > 2048 || (config.channels != 1 && config.channels != 2 && config.channels != 8)) {
        result = kInvalidArgument;
        return {};
    }
    std::lock_guard lock(impl_->mutex);
    if (!impl_->device || impl_->stopped) { result = kOutputAborted; return {}; }
    std::erase_if(impl_->ports, [](const auto& port) { return Inspect(port).retired; });
    if (impl_->ports.size() >= 16) { result = kOutputNoMemory; return {}; }
    result = kDeviceFailure;
    SDL_AudioSpec device{};
    int device_frames{};
    if (!SDL_GetAudioDeviceFormat(impl_->device, &device, &device_frames) || device_frames <= 0 || device.freq <= 0) return {};
    auto port = std::make_shared<Port>();
    port->configuration = config;
    port->downmix = config.channels == 8 && device.channels == 2;
    port->output_channels = port->downmix ? 2u : config.channels;
    port->volume.fill(32768);
    port->scratch.resize(config.frames * port->output_channels);
    port->status.stream_id = next_id++;
    const auto period = static_cast<unsigned>((48000ULL * device_frames + device.freq - 1) / device.freq);
    port->status.device_capacity = Capacity(config.frames, period);
    SDL_AudioSpec source{SDL_AUDIO_F32, static_cast<int>(port->output_channels), 48000};
    port->stream.reset(SDL_CreateAudioStream(&source, &device));
    if (!port->stream || !SDL_SetAudioStreamGetCallback(port->stream.get(), Supply, port.get())) return {};
    impl_->ports.push_back(port);
    if (!SDL_BindAudioStream(impl_->device, port->stream.get())) {
        impl_->ports.pop_back();
        return {};
    }
    NativeLogf("{\"event\":\"native_audio_stream\",\"backend\":\"sdl\",\"stream\":%" PRIu64
               ",\"device_rate\":%d,\"device_frames\":%d,\"channels\":%u,\"output_channels\":%u}\n",
               port->status.stream_id, device.freq, device_frames, config.channels, port->output_channels);
    result = 0;
    return port;
}

long OutputEngine::Submit(const std::shared_ptr<Port>& port, const void* data) {
    const auto arrived = MonotonicMicroseconds();
    std::unique_lock lock(port->mutex);
    auto& state = port->status;
    if (!data) ++port->drainers;
    ++state.waiting;
    port->changed.wait(lock, [&] {
        return state.closed || state.failure || (data ? port->queued + port->configuration.frames <= state.device_capacity :
            state.submitted_frames == state.consumed_frames);
    });
    --state.waiting;
    if (!data) {
        --port->drainers;
        port->playing = false;
    }
    if (state.closed) return kOutputAborted;
    if (state.failure || !data) return state.failure;
    port->packets.push_back(Convert(port->configuration, data));
    port->queued += port->configuration.frames;
    const auto accepted = MonotonicMicroseconds();
    state.submit_gap_us = state.last_submit_clock_us ? accepted - state.last_submit_clock_us : 0;
    state.submit_wait_us = accepted - arrived;
    state.max_submit_gap_us = std::max(state.max_submit_gap_us, state.submit_gap_us);
    state.max_submit_wait_us = std::max(state.max_submit_wait_us, state.submit_wait_us);
    state.last_submit_clock_us = accepted;
    ++state.submissions;
    state.submitted_frames += port->configuration.frames;
    state.pending = true;
    if (!port->last_report || accepted - port->last_report >= 1000000 || state.submit_gap_us >= 100000) {
        port->last_report = accepted;
        const auto snapshot = state;
        const auto queued = port->queued;
        const auto missing = port->missing_frames;
        lock.unlock();
        NativeLogf("{\"event\":\"native_audio_timing\",\"stream\":%" PRIu64 ",\"clock_us\":%" PRIu64
                   ",\"submitted_frames\":%" PRIu64 ",\"written_frames\":%" PRIu64 ",\"pending_frames\":%u"
                   ",\"device_capacity\":%u,\"submit_gap_us\":%" PRIu64 ",\"max_pump_gap_us\":%" PRIu64
                   ",\"underruns\":%" PRIu64 ",\"missing_frames\":%" PRIu64 ",\"last_underrun_clock_us\":%" PRIu64 "}\n",
                   snapshot.stream_id, accepted, snapshot.submitted_frames, snapshot.written_frames, queued,
                   snapshot.device_capacity, snapshot.submit_gap_us, snapshot.max_pump_gap_us,
                   snapshot.underruns, missing, snapshot.last_underrun_clock_us);
    }
    return 0;
}

long OutputEngine::Volume(const std::shared_ptr<Port>& port, unsigned flags, int value) {
    if ((flags & ~255u) || value < 0 || value > 32768) return kInvalidArgument;
    std::lock_guard lock(port->mutex);
    if (port->status.closed) return kOutputAborted;
    if (port->status.failure) return port->status.failure;
    for (unsigned i = 0; i < port->volume.size(); ++i) if (flags & (1u << i)) port->volume[i] = value;
    return 0;
}
long OutputEngine::Close(const std::shared_ptr<Port>& port) {
    std::unique_lock lock(port->mutex);
    if (port->status.closed) {
        port->changed.wait(lock, [&] { return port->status.retired; });
        return 0;
    }
    port->status.closed = true;
    port->changed.notify_all();
    auto stream = std::move(port->stream);
    lock.unlock();
    stream.reset();
    lock.lock();
    port->packets.clear();
    port->queued = port->status.padding = 0;
    port->status.pending = false;
    port->status.retired = true;
    port->changed.notify_all();
    return 0;
}
Snapshot OutputEngine::Inspect(const std::shared_ptr<Port>& port) {
    std::lock_guard lock(port->mutex);
    return port->status;
}
void OutputEngine::Stop() {
    std::lock_guard lock(impl_->mutex);
    if (std::exchange(impl_->stopped, true)) return;
    for (auto& port : impl_->ports) Close(port);
    impl_->ports.clear();
    if (impl_->device) SDL_CloseAudioDevice(impl_->device);
    if (impl_->initialized) SDL_QuitSubSystem(SDL_INIT_AUDIO);
}
}
