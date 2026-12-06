# Stock Module and Source Cross-Reference

The currently retained stock-module inventory contains one loadable module:
`analysis/stock/kernel/ko/utpa2k.ko`. The absence of other `.ko` files in the
local snapshot does not mean they are absent from the running kernel; many
MStar drivers are built in. Target `kallsyms.txt` is therefore the companion
inventory for built-ins.

| Stock artifact | Public source candidate | Evidence | Status |
| --- | --- | --- | --- |
| `utpa2k.ko` | T31 `drivers/mstar2/drv/utopia2k_builtin/` and `utopia2k_str/` | Same Utopia2K family; target imports CMA wrappers weakly and exposes HVD/MVD callback paths | Partial, not exact |
| `kdrv_xc.ko` | T31 `drivers/mstar2/drv/xc/` | Source directory exists; no target `.ko` retained for hash/symbol match | Source candidate only |
| `kdrv_alg.ko` | no target module retained | Search remains open across T31 branches | Not found locally |
| `kdrv_dolby_vision.ko` | T31 `drivers/mstar2/drv/dolby/` | Driver family source present; target binary absent | Partial source |
| `mdrv_ldm.ko` | T31 panel/lighting-related directories, no confirmed LDM implementation | Target binary absent | Not found locally |
| `mdrv-util.ko` | T31 `drivers/mstar2/drv/util/Makefile` | Makefile builds `mdrv-util.o`, previously confirmed | Strong build-reference match |
| `mali.ko` | T31 UMP support only | No exact target Mali kernel/userspace source in reviewed tree | Header/partial |

Future module additions must record ELF `vermagic`, exported/imported symbols,
and the exact source path before their status is raised above “candidate”.
