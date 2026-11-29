#include "media/playback_session.h"
#include <fcntl.h>
#include <unistd.h>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        kt::content::NodeInfo info{};
        info.size = std::filesystem::file_size(argv[1]);
        int fd = open(argv[1], O_RDONLY | O_CLOEXEC);
        if (fd < 0) return 1;
        auto movie = std::make_shared<kt::content::ReadOnlyFile>(fd, info);
        kt::media::Reader reader(movie);
        std::uint64_t audio_frames{};
        unsigned video_frames{};
        long double squares{};
        for (const auto& stream : reader.Streams()) {
            for (;;) {
                const auto frame = reader.Read(stream.index);
                if (frame.end) break;
                if (stream.kind == kt::media::Kind::Video) {
                    if (frame.timestamp != video_frames * 2500000LL ||
                        std::abs(static_cast<int>(frame.bytes.at(0)) - 81) > 4) return 1;
                    ++video_frames;
                } else {
                    for (std::size_t offset = 0; offset < frame.bytes.size(); offset += 4) {
                        std::int16_t sample;
                        std::memcpy(&sample, frame.bytes.data() + offset, sizeof(sample));
                        squares += static_cast<long double>(sample) * sample;
                        ++audio_frames;
                    }
                }
            }
        }
        const auto rms = std::sqrt(squares / std::max<std::uint64_t>(1, audio_frames));
        return video_frames == 3 && audio_frames >= 35000 && audio_frames <= 38000 && rms > 2000 && rms < 4000 &&
            kt::media::PlaybackSessionSelfTest(movie, audio_frames) ? 0 : 1;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
