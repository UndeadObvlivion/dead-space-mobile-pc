// Clean-room host audio backend replacing im::SoundManager + EAAudioCore with
// pure-C++ EA-XAS1 decoding (sps_decode.h) and multi-voice SDL2 mixing (audio_mixer.h).
#pragma once

namespace native_audio {

void set_requested(bool on);
bool requested();
bool active();

// Optional raw 44.1 kHz stereo S16 PCM capture path (mirrors --dump-audio).
void set_dump_path(const char* path);

// Installs im::SoundManager entry hooks. Must be called before SoundManager runs.
bool install();

// Stops mixing and closes the host SDL2 audio device cleanly.
void shutdown();

}  // namespace native_audio
