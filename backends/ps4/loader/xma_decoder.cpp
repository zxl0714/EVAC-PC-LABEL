#include "xma_decoder.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string_view>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/mem.h>
// The SDK builds this decoder but only registers the raw-frame decoder used
// by the Xbox 360 audio runtime. These files are complete XMA2 streams.
extern AVCodec ff_xma2_decoder;
}

namespace cave::ps4 {
namespace {
// The pinned decoder emits the XMA synthesis delay. Verified against the
// standalone XMA2 decoder on every cue from the original soundtrack.
constexpr unsigned kDecoderDelay = 576;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void Append(std::vector<std::uint8_t>& bytes, std::string_view text) {
    bytes.insert(bytes.end(), text.begin(), text.end());
}

void Append(std::vector<std::uint8_t>& bytes, std::uint32_t value, unsigned count = 4) {
    for (unsigned i = 0; i < count; ++i) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

}
std::vector<std::uint8_t> DecodeXma2(const Xma& xma) {
    const auto free_context = [](AVCodecContext* value) { avcodec_free_context(&value); };
    const auto free_packet = [](AVPacket* value) { av_packet_free(&value); };
    const auto free_frame = [](AVFrame* value) { av_frame_free(&value); };
    std::unique_ptr<AVCodecContext, decltype(free_context)> context(avcodec_alloc_context3(&ff_xma2_decoder), free_context);
    std::unique_ptr<AVPacket, decltype(free_packet)> packet(av_packet_alloc(), free_packet);
    std::unique_ptr<AVFrame, decltype(free_frame)> frame(av_frame_alloc(), free_frame);
    Require(context && packet && frame, "Cannot allocate X Arrange decoder");
    context->channels = 2;
    context->channel_layout = AV_CH_LAYOUT_STEREO;
    context->sample_rate = static_cast<int>(xma.rate);
    context->block_align = kXmaPacketBytes;
    const auto extra = xma.format.subspan(18);
    context->extradata = static_cast<std::uint8_t*>(av_mallocz(extra.size() + AV_INPUT_BUFFER_PADDING_SIZE));
    Require(context->extradata != nullptr, "Cannot allocate X Arrange format");
    std::ranges::copy(extra, context->extradata);
    context->extradata_size = static_cast<int>(extra.size());
    Require(avcodec_open2(context.get(), &ff_xma2_decoder, nullptr) >= 0 &&
        av_new_packet(packet.get(), kXmaPacketBytes) >= 0, "Cannot initialize X Arrange decoder");

    std::vector<std::uint8_t> wav;
    const auto pcm_bytes = xma.samples * 4;
    const auto loop_bytes = xma.loop_length ? 68u : 0u;
    wav.reserve(44 + pcm_bytes + loop_bytes);
    Append(wav, "RIFF"); Append(wav, 36 + pcm_bytes + loop_bytes);
    Append(wav, "WAVEfmt "); Append(wav, 16); Append(wav, 1, 2); Append(wav, 2, 2);
    Append(wav, xma.rate); Append(wav, xma.rate * 4); Append(wav, 4, 2); Append(wav, 16, 2);
    Append(wav, "data"); Append(wav, pcm_bytes);
    unsigned skip = kDecoderDelay, remaining = xma.samples;
    const auto drain = [&] {
        for (;;) {
            const auto status = avcodec_receive_frame(context.get(), frame.get());
            if (status == AVERROR(EAGAIN) || status == AVERROR_EOF) return;
            Require(status >= 0 && frame->format == AV_SAMPLE_FMT_FLTP && frame->nb_samples > 0 &&
                frame->channels == 2 && frame->extended_data[0] && frame->extended_data[1],
                "Cannot decode X Arrange audio");
            const auto samples = static_cast<unsigned>(frame->nb_samples);
            const auto start = (std::min)(skip, samples);
            const auto count = (std::min)(remaining, samples - start);
            skip -= start;
            remaining -= count;
            const auto* left = reinterpret_cast<const float*>(frame->extended_data[0]);
            const auto* right = reinterpret_cast<const float*>(frame->extended_data[1]);
            for (unsigned i = start; i < start + count; ++i) {
                for (const auto sample : {left[i], right[i]}) {
                    const auto clipped = std::clamp(sample, -1.0f, 32767.0f / 32768.0f);
                    Append(wav, static_cast<std::uint16_t>(std::lround(clipped * 32768.0f)), 2);
                }
            }
        }
    };
    for (auto packets = xma.packets; !packets.empty(); packets = packets.subspan(kXmaPacketBytes)) {
        Require(av_packet_make_writable(packet.get()) >= 0, "Cannot write X Arrange packet");
        std::ranges::copy(packets.first(kXmaPacketBytes), packet->data);
        Require(avcodec_send_packet(context.get(), packet.get()) >= 0, "Cannot submit X Arrange packet");
        drain();
    }
    Require(avcodec_send_packet(context.get(), nullptr) >= 0, "Cannot finish X Arrange stream");
    drain();
    Require(remaining == 0 && wav.size() == 44 + pcm_bytes, "Incomplete X Arrange PCM");
    if (xma.loop_length) {
        Append(wav, "smpl"); Append(wav, 60);
        for (const auto field : {0u, 0u, 1000000000u / xma.rate, 60u, 0u, 0u, 0u, 1u, 0u,
                                 0u, 0u, xma.loop_start, xma.loop_start + xma.loop_length - 1, 0u, 0u}) {
            Append(wav, field);
        }
    }
    return wav;
}
}
