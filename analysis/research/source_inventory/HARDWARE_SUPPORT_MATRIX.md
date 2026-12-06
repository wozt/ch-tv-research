# CHiQ U43H7L Source Support Matrix

| Component CHiQ | Stock module/library evidence | Public source found | Platform | Correspondence | Confidence |
| --- | --- | --- | --- | --- | --- |
| SoC/board family | MSD6886, M7322/Monaco identifiers | T31 `hal/m7322/`, M7322 DTS and config | M7322, Linux 4.9 | Same SoC family; board differs | Strong match |
| Boot layout | MBoot, `mmap.ini`, OAD/KL research | Local MStar MBoot SDK; T31 U-Boot source | Supernova/MStar | APIs/config families match | Nearby variant |
| Linux base | stock `Linux 4.9.44+ #2`, kallsyms | T31 Linux 4.9.44 | M7322 | Same upstream/version family; board/config/product differ | Strong match |
| Utopia2K | `utpa2k.ko` | T31 `drv/utopia2k_builtin/Kconfig` only; `utopia2k_str` source separately reviewed | M7322 | Configuration is not an implementation; target module remains binary-only | Configuration/header only |
| CMA pool | `liblinux.so`, `/dev/cmapool`, `utpa2k.ko` imports | T31 `drv/cma_pool/mdrv_cma_pool.c` | M7322 4.9 | ioctl/layout match target wrapper | Strong match |
| MPool/MIOMAP/MIU | `liblinux.so`, target kallsyms | T31 `drv/mpool`, `iomap`, `miu` | M7322 | Same subsystem, version differs | Strong family match |
| HDMI/XC | target XC/TVOS libraries, loaded `kdrv_xc` | T31 `drv/xc/Kconfig` only; HDMI TX C sources are separate | M7322 | XC configuration reference only; no XC C source in reviewed branch | Configuration only |
| Display/GOP/GFX | DirectFB/Mali/TVOS libraries | T31 `drv/graphic`, `gflip`, `fusion`, `pnl_cust` | M7322 | Kernel/display driver family | Strong family match |
| GPU | target `mali` module and `libMali.so` | T31 vendor Mali Bifrost kernel C source; `drv/ump` has no files; no Mali-470 userspace | Different GPU generation | C source exists but is not target-compatible | Nearby variant |
| VDEC/HVD/MVD | `libapiVDEC.so`, `libvdplayer.so`, `utpa2k.ko` | Utopia/build headers; no exact target VDEC implementation located | MStar | ABI and callbacks partially recoverable | Header/partial |
| Audio/MAD/R2 | stock `MStarMADNo00` / `mad_pcm`, audio libraries | T31 `alsa_audio_driver` C + `hal/m7322/alsa_audio_driver` C | M7322 | Same driver/card/PCM names; target config may differ | Strong match |
| IR/input | stock input inventory | T31 `ir`, `ir_mirc`, `gpio`, `iic` | M7322 | Driver family | Strong family match |
| eMMC/storage/network | stock kernel/kallsyms | T31 `mmc`, `fcie`, `sdmmc`, `emac`, `gmac`, `mt76x8` | M7322 | Family source, board peripherals unknown | Strong family match |
| DVB/TSP | target loaded tuner/dish modules, TVOS DMX APIs | no exact target demod module C source confirmed | MStar | Driver gap; do not infer from generic DVB | Not found |
| Power/PM | target kernel symbols | T31 `pm`, `dvfs`, `lp_standby`, `rtc`, `clkm` | M7322 | Family source | Strong family match |
| TEE/secure boot | secure partitions/OP-TEE artifacts | T31 `optee_linuxdriver`, `tee_api`, `tee_shm`, `sc`; MBoot SDK | M7322 | Architecture reference only | Partial source |

No row authorises a runtime call, a physical mapping, or replacement of a
stock component. In particular, a source family match is not a binary match.
