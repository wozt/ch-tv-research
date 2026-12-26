# M7322 SUB Decode / PIP Capability Assessment

## Decision

The CHiQ U43H7L target binary stack contains a real VDEC MAIN/SUB abstraction,
but its active product configuration does **not** provision a usable secondary
PIP decode/display path. No VDEC, VMBX, CMA/MMA, XC, or PIP operation was run
to reach this result.

The blocker is now concrete rather than generic: the active project rule sets
`PIP_ENABLE=0` and declares that the disabled feature would require
`E_MMAP_ID_XC_SUB_FB`, `E_MMAP_ID_VDEC_SUB_BITSTREAM`, and
`E_MMAP_ID_VDEC_SUB_FRAMEBUFFER`. None of those three MMAP symbols exists in
the active `mmap.ini`. The similarly named `*_SD` ranges are exact aliases of
the primary buffers, not independent SUB buffers.

## 1. Read-only target configuration evidence (Dec. 9, 2026)

The current TV supplied `/config/mmap.ini` through the established read-only
`tvctl.py` collection path. `/config/mmaps.ini` does not exist. The collection
also captured `/proc/iomem`, `/proc/meminfo`, `/proc/cmdline`, the Device Tree,
and product multimedia settings; raw copies remain private under
`analysis/logs/` and are excluded from GitHub.

| Item | Active target result | Meaning / limit |
|---|---|---|
| `PIP_ENABLE` | `0` in `ProjectRule.ini` | Product feature is disabled; the rule lists the three boot resources it would need. |
| `XC_SUB_FB` | absent | No dedicated SUB scaler framebuffer is provisioned. |
| `VDEC_SUB_BITSTREAM` | absent | No independent SUB elementary-stream range is provisioned. |
| `VDEC_SUB_FRAMEBUFFER` | absent | No independent SUB decoded-frame range is provisioned. |
| `VDEC_MVC_*` | absent | No MVC-specific MMAP range is provisioned. |
| `VDEC_BITSTREAM_SD` | `0x08c00000`, `0x01000000`, layer 2 | Exact alias of `VDEC_BITSTREAM`; not a second reservation. |
| `VDEC_FRAMEBUFFER_SD` | `0x09c00000`, `0x0ac00000`, layer 2 | Exact alias of `VDEC_FRAMEBUFFER`; not a second reservation. |
| Customer PIP tables | `PipModeTable_No_DualDecode.ini` paths; `/config/Pip` absent | Product selects a no-dual-decode policy and ships no referenced table directory. |
| Generic Linux CMA | `CmaTotal: 16384 kB`, `CmaFree: 15888 kB` | Kernel generic-CMA accounting only; not a VDEC allocation grant. |

The actual primary layout is:

```text
VDEC_CPU         0x087c0000 .. 0x08ac0000  (3 MiB)
VDEC_SHARE_MEM   0x08ac0000 .. 0x08b20000  (384 KiB)
unlabelled gap   0x08b20000 .. 0x08c00000  (not free by inference)
VDEC_BITSTREAM   0x08c00000 .. 0x09c00000  (16 MiB)
VDEC_FRAMEBUFFER 0x09c00000 .. 0x14800000 (172 MiB)
```

The Device Tree supplies allocator-policy tags `vdec_es` (16 MiB) and
`vdec_fb` (236 MiB maximum), both MIU0 and heap type 0. It has no `vdec_sub`
or `xc_sub` tag. These are maximum-size metadata, not physical allocations;
the different `vdec_fb` limit must not be conflated with the static 172 MiB
MMAP framebuffer, and neither tag grants this application ownership.

## 2. What the target implementation really contains

The target `utpa2k.ko` and `libapiVDEC.so` retain HVD MAIN/SUB code paths,
including `MApi_VDEC_EX_V2_GetFreeStream`, `MDrv_HVD_EX_GetFreeStream`, the
messages `Not Support Multi Main Stream` and `Not Support Multi Sub Stream`,
and MVC second-elementary-stream controls. This proves an implementation
family with distinct logical roles. It does not prove two concurrent H.264
tasks on this product.

The exact public M7322 T31/T22 headers define `VDEC_EX_V2_MAX_DEC_NUM` as 2,
MAIN and SUB stream enums, and distinct MAIN/SUB callback enums. The older T1
reference routes the two roles to `MDrv_HVD_EX_GetFreeStream` with the
corresponding driver stream selector. Those sources are useful family context,
not an ABI or capability proof for the target firmware.

Target static code also contains generic-N bookkeeping with 16 positions and
global task create/delete routes. Neither the 16 bookkeeping entries nor the
reference maximum two proves a usable two-decoder hardware capacity. In
particular, target teardown can reach `HAL_VPU_EX_TaskDelete`; its last-task
predicate and a TVOS-safe external reference count are not recovered.

## 3. MMSDK and multimedia configuration

`libmmsdk_porting.so` contains names for `VDEC_SUB_FRAMEBUFFER`,
`VDEC_SUB_BITSTREAM`, and MVC buffers because its 42-ID dispatcher is a
superset of product configurations. In this product those names have no
backing MMAP definition, so name presence does not establish a resolvable
buffer record. Conversely, `libmmsdk.so` contains multi-decode source/log
strings and buffer classes, but also the target diagnostic `Porting layer
isn't support multi decode api now`. The active `mm_cfg.ini` setting
`MultiDecode = TRUE` is per multimedia application/player policy; it cannot
create missing boot reservations or prove a second VPU task is admitted.

The existing PipManager Binder client/service and low-level XC SUB symbols are
not a safe shortcut. The Control PIP lifecycle is product-gated, XC is owned
exclusively by TVOS, and an earlier SUB-window attempt panicked precisely
because the absent boot resources were not supplied. No Binder or XC method
is to be called for capability probing.

## 4. Frame export and backend consequence

The existing `GetNextDispFrame`/`ReleaseFrame` reconstruction still proves an
opaque stock-owned descriptor and exact token-pair release, not an
application-owned YUV surface. OMX has an internal copy/detile branch, but
source mapping, cache ordering, and callback ownership are unproven. The
already implemented I420 renderer remains the only approved output path.

An eventual hardware backend would require all of the following before a
test: an authorised session acquisition route, application-owned allocation
contract, cache/VPU synchronization, an owned image descriptor or supported
copy callback, exact-once release semantics, and proof that session teardown
cannot reset TVOS VPU state. The missing SUB MMAP/XC provisioning alone rules
out native PIP as that route on the current firmware.

## 5. Reproducibility

`scripts/mmap_memory_map.py` parsed the private active configuration and
reported the aliases above. `scripts/dt_buf_tag_inventory.py` reads an
extracted Device Tree snapshot and reports raw `buf_tag` metadata without
claiming allocations or addresses. Its unit test uses a synthetic temporary
tree; neither tool talks to the TV or opens a device node.
