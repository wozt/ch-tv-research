# Stock Module and Source Cross-Reference

The only retained local `.ko` file is
`analysis/stock/kernel/ko/utpa2k.ko`. This is a preservation fact, not the
complete stock load list. `analysis/stock/kernel/KERNEL.md` records that the
running system identified `mali`, `utpa2k`, `mdrv_tuner_R842/AV2017`,
`mdrv_dish_RT5047`, `kdrv_dolby_vision`, `kdrv_alg`, `mdrv_ldm`, `kdrv_xc`,
`mdrv_util`, Wi-Fi/BT, ALSA, and USB modules. Kallsyms further records the
MStar media character-device families. Most corresponding binaries were not
retained locally, so the table distinguishes runtime identification from an
available object for binary comparison.

| Stock artifact | Public source candidate | Evidence | Status |
| --- | --- | --- | --- |
| `utpa2k.ko` | T31 `drivers/mstar2/drv/utopia2k_builtin/Kconfig` and `utopia2k_str/` | Builtin directory contains only Kconfig in reviewed branch; it is not source for the target module | Configuration only |
| `kdrv_xc.ko` | T31 `drivers/mstar2/drv/xc/Kconfig` | Reviewed directory contains Kconfig only, no XC C source | Configuration only |
| `kdrv_alg.ko` | no target module retained | Identified by the stock runtime record; no retained binary/source match | Runtime name only |
| `kdrv_dolby_vision.ko` | T31 `drivers/mstar2/drv/dolby/Kconfig` | Configuration switches only, no Dolby C source in reviewed branch | Configuration only |
| `mdrv_ldm.ko` | U-Boot `drvLDM.h` headers for other SoCs | No M7322 LDM C source or target binary retained | Header only / not found |
| `mdrv-util.ko` | T31 `drivers/mstar2/drv/util/Makefile` | Stock runtime record names it; no local `.ko` retained. Makefile is build evidence only | Runtime name + build script |
| `mali.ko` | T31 vendor Mali Bifrost kernel package | Real C source, but different Bifrost/M7632 family; target is Mali-470 | Nearby variant |

Future module additions must record ELF `vermagic`, exported/imported symbols,
and the exact source path before their status is raised above “candidate”.
