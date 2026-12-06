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

## Dec. 6 VDEC-source search result

The exact revisions listed in `VIDEO.md` were inspected for VDEC API, HVD,
MVD, VPU, NDEC, resource-manager, and multimedia-resource producer paths.
Amazon T1 supplies GPL implementation-family sources; T31 supplies exact
M7322 headers and a static `libapiVDEC.a`, but no matching VDEC/HVD/MVD C
implementation in the examined M7322 paths. T22 and the other locally indexed
Amazon branches did not provide a closer matching userspace VDEC
implementation. The Utopia and Toysoft mirrors are non-publishable local
comparison inputs, not a source of target-compatible code.

Moonlight issue 501 supplies only logs from an LG MStar platform. It supports
the hypothesis that VPU shared memory and external-port setup precede V2 init,
but it cannot establish the CHiQ command ABI or safety. The producer of the
larger resource record consumed by CHiQ `libvdplayer.so` remains unlocated;
the 0x38-byte `PT_MMAP_GetBuffer` photo/XC table is explicitly excluded as
that producer.
