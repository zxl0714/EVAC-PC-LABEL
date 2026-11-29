#include "reader.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#include <algorithm>
#include <cerrno>
#include <limits>
#include <map>
#include <span>

namespace kt::media {
namespace {
constexpr AVRational media_time{1, 10000000};
void Check(int code, const char* operation) {
    if (code < 0) throw Failure(code, operation);
}

// A demuxer has one independent cursor on the verified content lease. It
// cannot open companions, URLs or paths named by the input container.
struct Demux {
    std::shared_ptr<content::ReadOnlyFile> file;
    std::int64_t offset{};
    AVFormatContext* format{};
    AVIOContext* io{};
    static int Read(void* opaque, std::uint8_t* output, int size) noexcept {
        auto& self = *static_cast<Demux*>(opaque);
        if (size < 0) return AVERROR(EINVAL);
        try {
            const auto copied = self.file->ReadAt(self.offset, {reinterpret_cast<std::byte*>(output), static_cast<std::size_t>(size)});
            self.offset += copied;
            return copied ? static_cast<int>(copied) : AVERROR_EOF;
        } catch (...) { return AVERROR(EIO); }
    }
    static std::int64_t Seek(void* opaque, std::int64_t delta, int flags) noexcept {
        auto& self = *static_cast<Demux*>(opaque);
        const auto end = static_cast<std::int64_t>(self.file->Size());
        switch (flags & ~AVSEEK_FORCE) {
        case AVSEEK_SIZE: return end;
        case SEEK_SET: break;
        case SEEK_CUR: if (__builtin_add_overflow(delta, self.offset, &delta)) return AVERROR(EINVAL); break;
        case SEEK_END: if (__builtin_add_overflow(delta, end, &delta)) return AVERROR(EINVAL); break;
        default: return AVERROR(EINVAL);
        }
        if (delta < 0 || delta > end) return AVERROR(EINVAL);
        return self.offset = delta;
    }
    explicit Demux(std::shared_ptr<content::ReadOnlyFile> input) : file(std::move(input)) {
        if (!file || !file->Size() || file->Size() > INT64_MAX) throw Failure(AVERROR_INVALIDDATA, "Movie extent");
        try {
            auto* buffer = static_cast<std::uint8_t*>(av_malloc(32768));
            if (!buffer) throw std::bad_alloc();
            io = avio_alloc_context(buffer, 32768, 0, this, Read, nullptr, Seek);
            if (!io) { av_free(buffer); throw std::bad_alloc(); }
            format = avformat_alloc_context();
            if (!format) throw std::bad_alloc();
            format->pb = io;
            format->flags |= AVFMT_FLAG_CUSTOM_IO;
            format->io_open = [](AVFormatContext*, AVIOContext**, const char*, int, AVDictionary**) { return AVERROR(EPERM); };
            Check(avformat_open_input(&format, nullptr, nullptr, nullptr), "Open movie");
            Check(avformat_find_stream_info(format, nullptr), "Read movie tracks");
            if (!format->nb_streams || format->nb_streams > 16) throw Failure(AVERROR_INVALIDDATA, "Movie track count");
        } catch (...) { Close(); throw; }
    }
    void Close() {
        avformat_close_input(&format);
        if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    }
    ~Demux() { Close(); }
    Demux(const Demux&) = delete;
};

Stream Describe(AVFormatContext* format, unsigned index) {
    auto* track = format->streams[index];
    const auto* par = track->codecpar;
    Stream info{}; info.index = index;
    if (par->codec_type == AVMEDIA_TYPE_VIDEO) {
        auto fps = av_guess_frame_rate(format, track, nullptr);
        if (par->width <= 0 || par->height <= 0 || par->width > 4096 || par->height > 4096 ||
            (par->width | par->height) % 2 || fps.num <= 0 || fps.den <= 0) throw Failure(AVERROR_INVALIDDATA, "NV12 movie profile");
        info.kind = Kind::Video; info.width = info.stride = par->width; info.height = par->height;
        info.rate_numerator = fps.num; info.rate_denominator = fps.den;
    } else if (par->codec_type == AVMEDIA_TYPE_AUDIO) {
        if (par->ch_layout.nb_channels < 1 || par->ch_layout.nb_channels > 2 ||
            par->sample_rate < 8000 || par->sample_rate > 192000) throw Failure(AVERROR_INVALIDDATA, "PCM16 movie profile");
        info.kind = Kind::Audio; info.channels = par->ch_layout.nb_channels; info.sample_rate = par->sample_rate;
    } else {
        throw Failure(AVERROR_INVALIDDATA, "Unsupported movie track");
    }
    return info;
}

// A title can poll audio and video independently or disable one track.
// Separate demuxers keep lookahead bounded even with only one track enabled.
struct Decoder {
    Demux input;
    Stream info;
    AVCodecContext* codec{};
    AVPacket* packet{};
    AVFrame* frame{};
    SwsContext* video{};
    SwrContext* audio{};
    int audio_format = AV_SAMPLE_FMT_NONE;
    bool draining{};
    explicit Decoder(std::shared_ptr<content::ReadOnlyFile> file, Stream stream) : input(std::move(file)), info(stream) {
        try {
            const auto* par = input.format->streams[info.index]->codecpar;
            const auto* implementation = avcodec_find_decoder(par->codec_id);
            if (!implementation) throw Failure(AVERROR_DECODER_NOT_FOUND, "Movie decoder");
            codec = avcodec_alloc_context3(implementation);
            packet = av_packet_alloc(); frame = av_frame_alloc();
            if (!codec || !packet || !frame) throw std::bad_alloc();
            Check(avcodec_parameters_to_context(codec, par), "Movie codec parameters");
            codec->pkt_timebase = input.format->streams[info.index]->time_base;
            codec->thread_count = 2;
            Check(avcodec_open2(codec, implementation, nullptr), "Initialize movie decoder");
        } catch (...) { Close(); throw; }
    }
    void Close() {
        sws_freeContext(video); swr_free(&audio);
        av_frame_free(&frame); av_packet_free(&packet); avcodec_free_context(&codec);
    }
    ~Decoder() { Close(); }
    void Video(Frame& out) {
        if (frame->width != static_cast<int>(info.width) || frame->height != static_cast<int>(info.height))
            throw Failure(AVERROR_INPUT_CHANGED, "Movie frame dimensions changed");
        video = sws_getCachedContext(video, frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                    frame->width, frame->height, AV_PIX_FMT_NV12, SWS_POINT, nullptr, nullptr, nullptr);
        if (!video) throw Failure(AVERROR(ENOMEM), "NV12 conversion");
        out.bytes.resize(static_cast<std::size_t>(info.stride) * info.height * 3 / 2);
        auto* pixels = reinterpret_cast<std::uint8_t*>(out.bytes.data());
        std::uint8_t* dst[4]{pixels, pixels + info.stride * info.height};
        const int stride[4]{static_cast<int>(info.stride), static_cast<int>(info.stride)};
        if (sws_scale(video, frame->data, frame->linesize, 0, frame->height, dst, stride) != frame->height)
            throw Failure(AVERROR_INVALIDDATA, "Incomplete NV12 frame");
    }
    void Audio(Frame& out) {
        if (frame->ch_layout.nb_channels != static_cast<int>(info.channels) || frame->sample_rate != static_cast<int>(info.sample_rate)
            || frame->nb_samples < 1 || frame->nb_samples > frame->sample_rate * 4)
            throw Failure(AVERROR_INPUT_CHANGED, "Movie audio profile changed");
        if (!audio || frame->format != audio_format) {
            swr_free(&audio);
            Check(swr_alloc_set_opts2(&audio, &frame->ch_layout, AV_SAMPLE_FMT_S16, frame->sample_rate,
                    &frame->ch_layout, static_cast<AVSampleFormat>(frame->format), frame->sample_rate, 0, nullptr), "PCM16 format");
            Check(swr_init(audio), "Initialize PCM16 conversion");
            audio_format = frame->format;
        }
        out.bytes.resize(static_cast<std::size_t>(frame->nb_samples) * info.channels * 2);
        auto* dst = reinterpret_cast<std::uint8_t*>(out.bytes.data());
        const int samples = swr_convert(audio, &dst, frame->nb_samples,
            const_cast<const std::uint8_t**>(frame->extended_data), frame->nb_samples);
        Check(samples, "Convert PCM16 samples");
        out.bytes.resize(static_cast<std::size_t>(samples) * info.channels * 2);
    }
    Frame Next() {
        Frame output{}; output.stream = info;
        for (;;) {
            av_frame_unref(frame);
            const int result = avcodec_receive_frame(codec, frame);
            if (result == AVERROR_EOF) { output.end = true; return output; }
            if (result == 0) break;
            if (result != AVERROR(EAGAIN) || draining) throw Failure(result, "Decode movie frame");
            int read;
            do {
                av_packet_unref(packet);
                read = av_read_frame(input.format, packet);
            } while (read >= 0 && packet->stream_index != static_cast<int>(info.index));
            if (read == AVERROR_EOF) draining = true;
            else Check(read, "Read movie packet");
            Check(avcodec_send_packet(codec, draining ? nullptr : packet), "Queue movie packet");
        }
        auto* track = input.format->streams[info.index];
        if (frame->best_effort_timestamp == AV_NOPTS_VALUE) throw Failure(AVERROR_INVALIDDATA, "Missing movie timestamp");
        const auto origin = input.format->start_time == AV_NOPTS_VALUE ? 0 : av_rescale_q(input.format->start_time, AV_TIME_BASE_Q, media_time);
        output.timestamp = std::max<std::int64_t>(0, av_rescale_q(frame->best_effort_timestamp, track->time_base, media_time) - origin);
        output.duration = av_rescale_q(frame->duration, track->time_base, media_time);
        if (info.kind == Kind::Video) Video(output); else Audio(output);
        return output;
    }
};
}

struct Reader::Impl {
    std::shared_ptr<content::ReadOnlyFile> file;
    std::vector<Stream> streams;
    std::map<unsigned, std::unique_ptr<Decoder>> decoders;
    std::uint64_t duration{};
};
Reader::Reader(std::shared_ptr<content::ReadOnlyFile> file) : impl_(std::make_unique<Impl>()) {
    Demux input(file);
    impl_->file = std::move(file);
    if (input.format->duration <= 0) throw Failure(AVERROR_INVALIDDATA, "Invalid movie duration");
    impl_->duration = av_rescale_q(input.format->duration, AV_TIME_BASE_Q, media_time);
    for (unsigned i = 0; i < input.format->nb_streams; ++i) impl_->streams.push_back(Describe(input.format, i));
}
Reader::~Reader() = default;
const std::vector<Stream>& Reader::Streams() const { return impl_->streams; }
std::uint64_t Reader::Duration() const { return impl_->duration; }
Frame Reader::Read(unsigned index) {
    if (index >= impl_->streams.size()) throw Failure(AVERROR_STREAM_NOT_FOUND, "Movie track index");
    auto& decoder = impl_->decoders[index];
    if (!decoder) decoder = std::make_unique<Decoder>(impl_->file, impl_->streams[index]);
    return decoder->Next();
}
void Reader::Rewind() { impl_->decoders.clear(); }
}
