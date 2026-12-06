# Audio Sources

T31 contains real ALSA driver C source at
`kernel/mstar/t31/4.9/drivers/mstar2/drv/alsa_audio_driver/mdrv_audio.c` and
the M7322 HAL at `hal/m7322/alsa_audio_driver/mhal_audio.c`. The former
declares `_MAD_PCM_INSTANCE` as `mad_pcm`, names the card/driver MStar MAD,
and implements ALSA PCM open/prepare/trigger/interrupt paths. This directly
corresponds to the stock card `MStarMADNo00` and its eight `mad_pcm` devices
recorded in `analysis/audio_play/AUDIO.md`.

The related `hifi4dsp` and `r2` directories are subsystem references for DSP
and R2 control. Exact target DSP firmware and routing tables are still not
publicly matched.

No target-specific MAD DSP firmware, mixer configuration, speaker topology,
or proprietary audio library source has been matched. These paths are
classified as **nearby variants** until stock symbols, strings, or configs are
cross-referenced. The MAD PCM identity is a **strong implementation/name
match**; audio firmware and board routing remain **unconfirmed**.
