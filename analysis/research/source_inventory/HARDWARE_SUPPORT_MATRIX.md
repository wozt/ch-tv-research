# CHiQ U43H7L Source Support Matrix

| Component CHiQ | Stock module/library evidence | Public source found | Platform | Correspondence | Confidence |
| --- | --- | --- | --- | --- | --- |
| SoC/board family | MSD6886, M7322/Monaco identifiers | T31 `hal/m7322/`, M7322 DTS and config | M7322, Linux 4.9 | Same SoC family; board differs | Strong match |
| Boot layout | MBoot, `mmap.ini`, OAD/KL research | Local MStar MBoot SDK; T31 U-Boot source | Supernova/MStar | APIs/config families match | Nearby variant |
| Linux base | stock 3.1.10 artifacts/kallsyms | T31 Linux 4.9.44 | M7322 | Different kernel generation | Nearby variant |
| Utopia2K | `utpa2k.ko` | T31 `drv/utopia2k_builtin`, `utopia2k_str` | M7322 | Target module ABI still binary-only | Strong family match |
| CMA pool | `liblinux.so`, `/dev/cmapool`, `utpa2k.ko` imports | T31 `drv/cma_pool/mdrv_cma_pool.c` | M7322 4.9 | ioctl/layout match target wrapper | Strong match |
| MPool/MIOMAP/MIU | `liblinux.so`, target kallsyms | T31 `drv/mpool`, `iomap`, `miu` | M7322 | Same subsystem, version differs | Strong family match |
| HDMI/XC | target XC/TVOS libraries | T31 `drv/xc`, HDMI TX/RX-adjacent drivers | M7322 | Sources must be compared symbol-by-symbol | Partial source |
| Display/GOP/GFX | DirectFB/Mali/TVOS libraries | T31 `drv/graphic`, `gflip`, `fusion`, `pnl_cust` | M7322 | Kernel/display driver family | Strong family match |
| GPU | target `libMali.so` | `drv/ump`; no matching Mali userspace blob | M7322 | Kernel-side reference only | Partial source |
| VDEC/HVD/MVD | `libapiVDEC.so`, `libvdplayer.so`, `utpa2k.ko` | Utopia/build headers; no exact target VDEC implementation located | MStar | ABI and callbacks partially recoverable | Header/partial |
| Audio/MAD/R2 | stock audio libraries | T31 `alsa_audio_driver`, `hifi4dsp`, `r2` | M7322 | Family source | Nearby variant |
| IR/input | stock input inventory | T31 `ir`, `ir_mirc`, `gpio`, `iic` | M7322 | Driver family | Strong family match |
| eMMC/storage/network | stock kernel/kallsyms | T31 `mmc`, `fcie`, `sdmmc`, `emac`, `gmac`, `mt76x8` | M7322 | Family source, board peripherals unknown | Strong family match |
| DVB/TSP | target TVOS/VDEC/DMX APIs | no exact public T31 demod/tuner source confirmed | MStar | Driver gap | Not found |
| Power/PM | target kernel symbols | T31 `pm`, `dvfs`, `lp_standby`, `rtc`, `clkm` | M7322 | Family source | Strong family match |
| TEE/secure boot | secure partitions/OP-TEE artifacts | T31 `optee_linuxdriver`, `tee_api`, `tee_shm`, `sc`; MBoot SDK | M7322 | Architecture reference only | Partial source |

No row authorises a runtime call, a physical mapping, or replacement of a
stock component. In particular, a source family match is not a binary match.
