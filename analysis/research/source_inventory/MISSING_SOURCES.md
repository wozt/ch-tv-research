# Missing or Unconfirmed Sources

The following gaps are explicit and must not be hidden by similarly named
directories in public source trees.

| Needed component | Current best evidence | Missing proof |
| --- | --- | --- |
| CHiQ board DTS/panel configuration | M7322/JVC MSD6886 T31 overlays | Exact CHiQ board tree and panel data |
| Stock Linux 4.9.44+ build | kallsyms and binary artifacts | Matching source/config/toolchain and CHiQ board data |
| Target `utpa2k.ko` source | Utopia2K T31 directories | Exact module source and build options |
| HVD/MVD/VDEC implementation | target binary RE, partial headers | Target callback/control-memory source |
| GPU userspace/Mali native-buffer ABI | target `libMali.so` RE, UMP source | Matching userspace source and fence protocol |
| HDMI RX/TSP/DVB board integration | generic/source-family trees | Exact target driver/module and hardware config |
| Dolby vision/LDM target modules | directory/Kconfig candidates | Complete matching implementation and target binary |
| Target `mdrv_cma_pool_*` header revision | T22 Linux 4.9 copies match target ABI | Exact target kernel revision/build configuration |

Until a source is tied to target symbols, ABI, and configuration, it remains a
reference only. No missing-source gap can be bridged safely with guessed
addresses, guessed heap IDs, or a hardware test.
