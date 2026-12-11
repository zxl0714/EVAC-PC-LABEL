#include "spu_device.h"
#include "audio_trace.h"
#include "audio_capture.h"
#include "Iop_Spu2.h"
#include "spu_state.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace cave::ps2 {
class SpuDevice::Impl {
public:
    std::vector<uint8_t> ram=std::vector<uint8_t>(2u*1024u*1024u);
    Iop::CSpuSampleCache cache;
    Iop::CSpuIrqWatcher irq;
    Iop::CSpuBase core0{ram.data(),uint32_t(ram.size()),&cache,&irq,0};
    Iop::CSpuBase core1{ram.data(),uint32_t(ram.size()),&cache,&irq,1};
    Iop::CSpu2 registers{core0,core1};
    std::array<int16_t,MaxRenderFrames*2> core1Samples{};
    int32_t streamGain=32768,voiceGain=32768;
    unsigned tracedVoices=0;
    std::array<StreamStats,2> streams{};
    std::array<int64_t,2> lastStreamTrace{-1000,-1000};
};
SpuDevice::SpuDevice():impl(std::make_unique<Impl>()) {Reset();}
SpuDevice::~SpuDevice()=default;
void SpuDevice::Reset() {
    std::fill(impl->ram.begin(),impl->ram.end(),uint8_t{});
    impl->cache.Clear();impl->irq.Reset();
    impl->core0.Reset();impl->core1.Reset();impl->registers.Reset();
    impl->streams={};
    impl->core0.SetDestinationSamplingRate(SampleRate);
    impl->core1.SetDestinationSamplingRate(SampleRate);
}
void SpuDevice::SetVolumes(unsigned stream, unsigned voices) noexcept {
    impl->streamGain=int32_t(std::min(stream,100u)*32768u/100u);
    impl->voiceGain=int32_t(std::min(voices,100u)*32768u/100u);
}
uint16_t SpuDevice::Read16(uint32_t address) const {
    if(address<0x1f900000u || address>0x1f90fffeu || (address&1u))
        throw std::out_of_range("Unaligned or out-of-range SPU2 register");
    return uint16_t(impl->registers.ReadRegister(address));
}
void SpuDevice::Write16(uint32_t address,uint16_t value) {
    if(address<0x1f900000u || address>0x1f90fffeu || (address&1u))
        throw std::out_of_range("Unaligned or out-of-range SPU2 register");
    impl->registers.WriteRegister(address,value);
    const auto offset=address&0x3ffu;
    if(audio_trace::enabled && (offset==0x1a0u || offset==0x1a2u) && value) {
        const unsigned core=(address&0x400u)?1u:0u;
        auto& device=core?impl->core1:impl->core0;
        const uint32_t keys=uint32_t(value)<<(offset==0x1a2u?16u:0u);
        for(unsigned voice=0;voice<24 && impl->tracedVoices<256;++voice) {
            if(!(keys&(1u<<voice)))continue;
            ++impl->tracedVoices;
            const auto& channel=device.GetChannel(voice);
            std::osyncstream line(std::cerr);
            line<<"[ps2-audio-voice] ms="<<audio_trace::Milliseconds()<<" core="<<core<<" voice="<<voice
                <<" control=0x"<<std::hex<<device.GetControl()<<" start=0x"<<channel.address
                <<" repeat=0x"<<channel.repeat<<" pitch=0x"<<channel.pitch
                <<" left=0x"<<uint16_t(channel.volumeLeft)<<" right=0x"<<uint16_t(channel.volumeRight)
                <<" adsr=0x"<<uint16_t(channel.adsrLevel)<<','<<uint16_t(channel.adsrRate)<<" data=";
            for(unsigned i=0;i<32;++i)line<<unsigned(impl->ram[(channel.address+i)&(impl->ram.size()-1u)])<<',';
            unsigned nonzero=0,first=4096;
            for(unsigned i=0;i<4096;++i)if(impl->ram[(channel.address+i)&(impl->ram.size()-1u)]) {
                ++nonzero;first=std::min(first,i);
            }
            line<<" blockNonzero="<<std::dec<<nonzero<<" first="<<first;
            line<<std::dec<<'\n';
        }
    }
}
size_t SpuDevice::Transfer(unsigned core,std::span<uint8_t> bytes,bool toSpu) {
    if(core>1 || (bytes.size()&3u))throw std::invalid_argument("Invalid SPU2 DMA span");
    auto& spu=core?impl->core1:impl->core0;
    if(audio_trace::enabled && toSpu) {
        const auto now=audio_trace::Milliseconds();
        if(now-impl->lastStreamTrace[core]>=1000) {
            impl->lastStreamTrace[core]=now;
            const auto checked=bytes.first(std::min<size_t>(bytes.size(),2048));
            unsigned nonzero=0;int peak=0;
            for(size_t i=0;i+1<checked.size();i+=2) {
                int16_t sample{};std::memcpy(&sample,checked.data()+i,2);
                nonzero+=sample!=0;peak=std::max(peak,std::abs(int(sample)));
            }
            std::osyncstream(std::cerr)<<"[ps2-audio-source] ms="<<now<<" core="<<core
                <<" bytes="<<bytes.size()<<" checked="<<checked.size()<<" nonzero="<<nonzero
                <<" peak="<<peak<<" input="<<spu.m_inputVolL<<','<<spu.m_inputVolR
                <<" control="<<spu.GetControl()<<'\n';
        }
    }
    size_t offset=0;
    while(offset<bytes.size()) {
        const auto words=uint32_t(std::min<size_t>((bytes.size()-offset)/4u,256u));
        const auto done=spu.ReceiveDma(bytes.data()+offset,4u,words,toSpu?1u:0u);
        if(done>words)throw std::runtime_error("SPU2 DMA consumed beyond the supplied span");
        offset+=size_t(done)*4u;
        if(done<words)break;
    }
    // Count only accepted auto-DMA PCM blocks, not sample-bank uploads or retries.
    const auto mode=spu.GetTransferMode();
    if(toSpu && (mode==Iop::CSpuBase::TRANSFER_MODE_BLOCK_CORE0IN ||
                 mode==Iop::CSpuBase::TRANSFER_MODE_BLOCK_CORE1IN)) {
        auto& stats=impl->streams[core];
        stats.bytes+=offset;
        if(offset && std::ranges::any_of(bytes.first(offset),[](uint8_t b){return b!=0;}))
            stats.nonSilentBytes+=offset;
        if(offset<bytes.size())++stats.blocked;
    }
    return offset;
}
SpuDevice::StreamStats SpuDevice::TakeStreamStats(unsigned core) {
    auto stats=impl->streams.at(core);
    impl->streams[core]={};
    const auto& spu=core?impl->core1:impl->core0;
    stats.mode=spu.GetTransferMode();
    stats.left=spu.m_inputVolL;
    stats.right=spu.m_inputVolR;
    return stats;
}
void SpuDevice::Render(std::span<int16_t> stereo) {
    if(stereo.size()%2 || stereo.size()>MaxRenderFrames*2)
        throw std::invalid_argument("Invalid SPU2 stereo render span");
    impl->core0.Render(stereo.data(),unsigned(stereo.size()),impl->streamGain,impl->voiceGain);
    audio_capture::Append(0,stereo);
    // Preserve Play!'s core enable and core-to-core AVOL routing.
    if(impl->core1.IsEnabled()) {
        impl->core1.Render(impl->core1Samples.data(),unsigned(stereo.size()),impl->streamGain,impl->voiceGain);
        audio_capture::Append(1,std::span<const int16_t>(impl->core1Samples.data(),stereo.size()));
        for(size_t i=0;i<stereo.size();++i) {
            const auto volume=(i&1u)?impl->core1.m_extInputVolR:impl->core1.m_extInputVolL;
            Iop::CSpuBase::MixSamples(stereo[i],volume,&impl->core1Samples[i]);
            stereo[i]=impl->core1Samples[i];
        }
    }
    else if(audio_capture::capture) {
        std::fill_n(impl->core1Samples.data(),stereo.size(),int16_t{});
        audio_capture::Append(1,std::span<const int16_t>(impl->core1Samples.data(),stereo.size()));
    }
    audio_capture::Append(2,stereo);
}
bool SpuDevice::IrqPending() const {
    return impl->core0.GetIrqPending() || impl->core1.GetIrqPending();
}
std::vector<uint8_t> SpuDevice::SaveState() const {
    std::vector<uint8_t> bytes;
    bytes.reserve(impl->ram.size() + 16384);
    StateWriter writer(bytes);
    writer.Field(uint32_t{1});
    writer.Bytes(impl->ram);
    Iop::SpuStateAccess::Transfer(writer, impl->registers, impl->irq);
    return bytes;
}
void SpuDevice::LoadState(std::span<const uint8_t> state) {
    StateReader reader(state);
    uint32_t version{};
    reader.Field(version);
    if (version != 1) throw std::invalid_argument("Unknown SPU2 state version");
    // The replacement owns an empty ADPCM cache bound to its own sample RAM.
    // Decode fully before touching the playing device or its current user gains.
    SpuDevice restored;
    reader.Bytes(restored.impl->ram);
    Iop::SpuStateAccess::Transfer(reader, restored.impl->registers, restored.impl->irq);
    reader.Finish();
    restored.impl->streamGain = impl->streamGain;
    restored.impl->voiceGain = impl->voiceGain;
    impl.swap(restored.impl);
}
}
