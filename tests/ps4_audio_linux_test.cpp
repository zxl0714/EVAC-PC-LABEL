#include "audio/atrac9.h"
#include "audio/hevag.h"
#include "audio/pcm_output.h"
#include "audio/pcm_voice.h"

int main() {
    using namespace kt::audio;
    return AudioConversionSelfTest() && PcmVoiceSelfTest() && HevagSelfTest() && Atrac9SelfTest() ? 0 : 1;
}
