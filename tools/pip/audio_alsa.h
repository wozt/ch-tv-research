#ifndef CHIQ_PIP_AUDIO_ALSA_H
#define CHIQ_PIP_AUDIO_ALSA_H

#include <stddef.h>
#include <stdint.h>

struct pip_audio;

int pip_audio_open(struct pip_audio **out, const char *device,
                   unsigned rate, unsigned channels);
int pip_audio_submit(struct pip_audio *audio, uint8_t *data, size_t bytes,
                     uint64_t pts_ms);
int pip_audio_finish(struct pip_audio *audio);
long long pip_audio_clock_ms(struct pip_audio *audio);
uint64_t pip_audio_played_frames(struct pip_audio *audio);
uint64_t pip_audio_written_frames(struct pip_audio *audio);
unsigned pip_audio_buffer_frames(struct pip_audio *audio);
int pip_audio_is_finished(struct pip_audio *audio);
void pip_audio_close(struct pip_audio *audio);

#endif
