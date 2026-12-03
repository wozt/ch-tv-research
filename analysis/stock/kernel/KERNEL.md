# Kernel analysis — CHiQ U43H7L (KL partition)

Source image: `analysis/secureboot/partitions/KL_decrypted.bin` (0x8D8C98 bytes,
decrypted KL partition recovered from DRAM — see findings.md session 6).
Live symbol map: `analysis/stock/kernel/kallsyms.txt` (52 066 symbols,
`/proc/kallsyms`, kptr_restrict=0).

## Image layout / address mapping

- File offset 0 = phys `0x20207FC0`; kernel code range
  `0x20208000-0x209e7fff`, data `0x20a50000-0x20bab4df` (/proc/iomem).
- `virt = file_offset + 0xC0007FC0`  (PAGE_OFFSET 0xC0000000,
  phys_base such that virt 0xC0000000 -> phys 0x20200000).
- `_stext` = 0xC0008280 -> file 0x2C0. `_sinittext` = 0xC07E82E0,
  `_einittext` = 0xC0832648.
- File header (0x00-0x5F): `03 00 03 00`, VA ptrs 0xC5500008/0xC5500018,
  `Linux-4.9.44+` @ 0x20, ARM code from 0x60. No uImage/zImage magic.
- Bytes of the running kernel match the file except freed `__init`
  pages (reused after boot) — verified by chunk search
  (e.g. phys 0x20800000 chunk == file 0x5F8040).

## Build facts

- `Linux version 4.9.44+ #2 SMP PREEMPT Wed Jun 24 13:21:34 CST 2020`
- gcc 4.8.3 (Sourcery CodeBench 2014.05-29), build host mcpscf040.
- Modules enabled: `/lib/modules/{MStar_alsa,alsa,dish,ir,ldm,mali,
  tuner,usb,util,utopia,wifi,xc}`; only `utpa2k.ko` + `mdrv-util.ko`
  present as files, rest built-in (kallsyms shows `[module]` tags).
- No IKCONFIG (`/proc/config.gz` absent, no IKCFG in image).
- Loaded modules: mali, utpa2k (Utopia 2K middleware — huge ioctl
  surface: GOP/HDMI/VDEC/audio...), mdrv_tuner_R842/AV2017,
  mdrv_dish_RT5047, kdrv_dolby_vision, kdrv_alg, mdrv_ldm, kdrv_xc,
  mdrv_util, wifi/BT/alsa/usb.

## Security posture (weak — intended dev board style)

- `kptr_restrict=0` — full kernel pointers in /proc/kallsyms.
- `/dev/mem` readable everywhere (used for KL recovery); no
  STRICT_DEVMEM on RAM ranges.
- World-writable devices: `/dev/gflip`, `/dev/mali`, `/dev/malloc`,
  `/dev/scaler`, `/dev/semutex`, `/dev/system`, `/dev/miomap` (176),
  `/dev/mmcblk0rpmb` (!!), `/dev/opteearmtz00`.
- `dmesg_restrict` value unverified; `randomize_va_space` unset seen.

## Custom MStar char devices (major:minor from /proc/devices)

| dev | maj | notes |
ioctl handler (kallsyms) |
|-----|-----|-------|------------------------|
| XC | 147 | xc driver (kdrv_xc) |
| system | 148 | `_mod_sys_ioctl` @0xc0491440 |
| ir | 156 | `_mod_ir_ioctl` @0xc049390c |
| MSMAILBOX | 175 | `/dev/mailbox`, `/dev/msmailbox` — secure-world mailbox |
| miomap | 176 | `/dev/miomap` rw-rw-rw — phys mem map? `_MDrv_MIOMAP_Ioctl` @0xc0480e50 |
| mstar_share_resource | 193 | |
| mstar_util | 195 | mdrv-util.ko |
| env_handler | 199 | `env_handler_ioctl` @0xc04debbc — U-Boot env from Linux! |
| PM | 185 | `_MDrv_PM_io_ioctl` @0xc04e1944 |
| localdimming | 186 | |
| ModIIC | 138 | `_MDrv_IIC_Ioctl` @0xc0483f30 |
| malloc | 158 | `/dev/malloc` rw-rw-rw |
| mma | misc 57 | `mma_userdev_ioctl` @0xc04ec7b8 |
| smaf | misc 70 | `smaf_ioctl` @0xc04fd160 |
| opteearmtz00 | misc 58 | `tee_ioctl` @0xc04e32f0 + `_MDrv_TEESHM_Ioctl` @0xc04d2fe0 |
| MBXIO | — | `_MDrv_MBXIO_IOCtl` @0xc04b80e8 |
| GFLIP | 234 | `_MDrv_GFLIPIO_IOCtl` @0xc04c7ddc |
| SEMUTEX | 181 | `_MDrv_SEMUTEX_Ioctl` @0xc04ce650 |
| MPOOL | — | `_MDrv_MPOOL_Ioctl` @0xc0481598 |
| CPU | 190 | `_MDrv_CPU_Ioctl` @0xc04f1758 |
| ramlog | — | `ramlog_proc_ioctl` @0xc04d3bf4 (proc) |
| flash/eeprom | 154/153 | raw flash access? |

Video/media (utpa2k module, all root-only crw-------): gop(231),
vd(160), mvd(142), h264(174), jpeg(173), m4vd(139), mad(140),
miu(141), scaler(147), gflip(234), hdmi(137), dvbc(133),
tuner(184)/tunerS(194), dish(196), smart(146), tsp(149),
tvencoder(150), rvd(243), mediacodec(244), fw(246), aeon(163),
deb(130), ci(128), creader(129), dac(130?), eepro m(153).

## OP-TEE / secure world surface

- `/dev/opteearmtz00` (misc 58, world rw) — OP-TEE OS driver.
  Userspace client: `libteec.so` (pulled to analysis/stock/mslib/) —
  ioctls `TEE_ALLOC_SHM_IOC`, `TEE_OPEN_SESSION_IOC`,
  `TEE_INVOKE_COMMAND_IOC`, `TEE_REQUEST_CANCELLATION_IOC`.
- 20+ TAs in `/lib/optee_armtz/` + `/applications/optee_armtz/`
  (standard UUIDs: secure storage cb3e5ba0-..., system time, etc.
  plus MStar-custom ones — worth enumerating UUIDs vs known list).
- `libProvCA_optee.so` — provisioning CA via TEEC (UpdateLogic).
- `/dev/mmcblk0rpmb` — RPMB partition node world-accessible
  (still needs RPMB key for actual access).
- Kernel-side: `tee_ioctl`, `_MDrv_TEESHM_Ioctl` (TEE shared mem),
  `_MDrv_MBXIO_IOCtl` (mailbox — same mechanism MBOOT used for KL
  decryption via secure processor).

## Priority targets (next steps)

1. **env_handler_ioctl** — read/write U-Boot env from Linux?
   (bootcmd lives there; could enable boot tricks without UART).
2. **miomap / MIOMAP_Ioctl** — if it maps arbitrary phys mem, it's
   a cleaner /dev/mem (already have anyway).
3. **MBXIO/TEESHM** — can userspace trigger secure-world ops
   (decrypt/auth)? MBOOT used mailbox for KL — the kernel driver
   may expose the same commands. Biggest prize: invoke KL decrypt
   or key ops from Linux directly.
4. **Enumerate TA UUIDs** — identify crypto/secure-storage TAs and
   their command IDs (libteec makes invoking trivial once known).
5. ioctl numbers: extract from libs (libMStarSDK.so 4.4MB is the
   main userspace API — pull it) or disasm handlers in image at
   virt = kallsyms addr.
6. Modules on disk: utpa2k.ko, mdrv-util.ko — pull for offline
   ioctl RE (they're the bulk of custom ioctls).

## SMbx / secure-processor mailbox (session 7)

Goal: reach the secure-world crypto used by MBOOT `readKL` (decrypt KL,
armfw, optee partitions) from Linux userspace, RAM-only.

### Transport — fully decoded and WORKING

`/dev/msmailbox` (175:0, world rw). Raw ioctl client
(`tools/dfbtest/secmbox.c`) — no liblinux init needed:

| step | ioctl | arg |
|---|---|---|
| init | `0xC0106D00` | `{u32 port=2, u32 type=0, u32 timeout=1500, u32 0}` |
| register | `0xC00A6D02` | `{u32 msgid, u16 type, u16 out, u16 out}` (10B) |
| enable | `0xC0056D09` | 1 byte flag |
| send | `0xC0086D05` | `{u32 msg_ptr, u32 aux}` (kernel copies 24B msg) |
| recv | `0xC0146D07` | `{u32 msgid, u32 buf, u32 timeout_ms, u32 a, u32 b}` → 24B msg |

Init params come from `mapi_interface_common::CreateSystem`
(libMStarSDK 0x430ad004): `MsOS_Init → MDrv_MMIO_Init → MDrv_SEM_Init →
MDrv_MBX_Init(2,0,1500) → MDrv_MBX_Enable(1)`.
`MDrv_MBX_Init(1..4)` fails with "DMD_VD_MBX_Init more than twice"
(userspace guard in liblinux — chicken already owns it); raw ioctls
bypass this cleanly (per-fd context in kernel driver).

### SMbx message format (24 bytes, from `_CmdSMbxToGetDeviceID`)

```
+0  u32 = 2            +8  u32 = 0
+4  u32 = 1            +9  = 0x35 (SMbx cmd)  +10 = 5  +11 = 0x0A
+12..15 = phys addr BE +16..17 = len BE       +18..23 = 0
```

Response filter (`0x430fa140`): polls `MDrv_MBX_RecvMsg(0x34, buf, 5000)`
in an UNBOUNDED loop; accepts msg with `buf[8] <= 1` and `buf[10]` in
0..5 (per-code status bit in a mask; all cleared = success). Async
noise on class 0x34 (periodic 24B msgs, likely chicken traffic) is
discarded by this filter.

### Crypto API surface (libMStarSDK `mapi_secure`)

`GetInstance()` singleton works once the full utopia lib set is
preloaded (142 libs, load order from `/proc/<chicken>/maps`,
`/tmp/libs.txt` method in secsm2.c). `AutoTest()` runs and returns 34
(SymTestCase* short-circuit — likely `TEE_ENABLE=0` build flag).

Commands available: `_CmdSMbxToGetKey`, `GetKey`,
`_CmdSMbxToAssignDecryptedKey`, `_CmdSMbxToDoAesEncode/Decode`,
`DoAES128Decryption/Encryption`, `DoSHA256`, `DoRSA256`, `GetRandom`,
`GetDeviceID`, `IsSecureBootOn`, `GetBootConfig`, `SetKeyWithDecrypt`.
Data buffers are PHYSICAL addresses inside shared windows:
`E_MMAP_ID_HW_AES_BUF = 0x3F700000` (2MB, /dev/mem accessible),
`E_MMAP_ID_OPTEE_MEM_SHM = 0x3F900000` (7MB), `REE_HW_AES_BUF = 0x1CE000`.
AES engine: `MDrv_AESDMA_Init(0, buf, 2)`, `MDrv_AESDMA_Set_Clk(1)`.

### Current blocker

Commands are sent and ACKed at transport level (send/recv ioctls = 0)
but the secure processor never returns a valid response — recv filter
times out (CmdGetDeviceID → 0 after ~5s, PubGetDeviceID hangs in the
unbounded poll loop). Hypotheses:
1. SP binds responses to chicken's session/registration (per-fd or
   per-session state established at boot).
2. `TEE_ENABLE=0` / `SECURE_ENABLE` build flags gate the SMbx server.
3. Missing handshake command (no `_CmdSMbxToInit` found — DoSMbxInit
   only does RegisterMSG).
4. AESDMA pages @0x3F700000+0x1000..0x5000 contain live command-queue
   data — the engine is active; @0x4000 holds key-like material.

Next ideas: sniff a REAL chicken SMbx transaction (strace/ltrace on
chicken during DRM playback), check `MDrv_MBX_GetInformation` output,
or pivot to OP-TEE TA invocation (TAs are `YCED`-signed blobs —
encrypted, can't RE offline).

## SecureApi Binder service (session 7, BREAKTHROUGH)

`/mslib/libSecureApiService.so` — a Binder service **`mstar.SecureApi`**
hosted inside `tvos` (PID of /applications/bin/tvos, only process
holding it). Client API: `/mslib/libSecureApi.so` — C wrappers over
Android Binder (`BpSecureApi`), deps: libmdroid, libstdc++, pthread.

Usage (probe `tools/dfbtest/secsvc.c` / `secfull.c`):
```
dlopen("libSecureApi.so") → Oem_Secure_Init() → call wrappers
LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/TLS:/config:/lib
```

Init domains (all return 0): `Oem_Secure_Init`, `DDI_Secure_Init`,
`vuduDRM_Secure_Init` (+ `_DeInit` variants). `SecureApi::setListener`
auto-registers on first call.

### Verified working (return sane data, no hang)

- `OEM_UnitTest()` → 0
- `OEM_IsKeyboxValid()` → 0
- `OEM_GetDeviceID(buf,n)` → 0, fills buffer
- `GetDeviceID(buf,n)` → 1
- `OEM_GetRandom(buf,n)` → fills n random bytes
- `GetKeyData(buf,n)` → 0 (buffer contents look like pointers —
  signature may differ, needs re-check)
- **`DoSHA256(in,len,out)` → VERIFIED**: SHA256("abc") produced the
  exact known digest ba7816bf8f01cfea...20015ad — real secure hash
- `SetAesdmaClk(1)`, `GetRTC`

### Hangs (needs live SMbx/SP session — same wall as raw mailbox)

`GetKey`, `DoHMAC256` (arg guess may be wrong), likely `Vudu_*`,
`DoAES128*`, `SetKeyWithDecrypt`, `DDI_Read/Write_SecureFile`
(all `DDI_Get_SecureFileLength` names tried → -1; store may be empty
or need different naming — `_DDI_Open_SecureFile` takes TWO string
args in mapi_secure_storage).

### TEE secure storage map (`/certificate/tee/atee/<UUID>/`)

OP-TEE REE FS, filenames hex-encoded. Decoded contents:
- `40BE8709FB05E61198930002A5D5C51B` → `/certificate/hdcp2_key.bin`
- `C1509299902CCF4F802176721E671D73` → `/key/KpeKph`,
  `/certificate/netflix/keyLadder` (Netflix keys!)
- `A98BFFEDD679CE4AA3C827DCD51D21ED` → `ProvisionKeyBox.bin`
- `77205207DED3B34BB9976D393AE179D9` → `K-SoC-Transit`, `ulpk.dat`,
  `potk.dat`
- `79F0049A40988642AB92E65BE0885F95` → `zgpriv_inter.dat`
- `9A04F07998404286AB92E65BE0885F95` → `zgpriv_protected_inter.dat`
Files are `block0.x`+`meta.0` (TEE-encrypted at rest; need TA invoke
to read plaintext — TAs are YCED-signed blobs).

Other cert material: `/certificate/playready/{priv.dat,
devcerttemplate.dat,bgroupcert.dat}`, `/certificate/hdcp_key.bin`
(ref), `/certificate/netflix/{ESNID,padding}`, `/config/widevine/drm/`.
Widevine in sraf browser uses `libwidevine_c_wrapper_optee.so` /
`_r2tee.so` (OP-TEE path, not SMbx).

### Interpretation

The service wraps `mapi_secure` inside tvos where SMbx init happened
at boot with proper context. Functions that only need AESDMA/SW or
cached data work; anything requiring a live secure-processor
transaction hangs in the unbounded SMbx poll — same root cause as
the raw probes. The SP link is probably established/bound during
boot by tvos (or chicken) and our commands lack whatever session
state it expects.

## MStar secure-store format CRACKED (offline decryption)

`mapi_secure_storage` files carry the magic `MSTAR_SECURE_STORE_FILE_MAGIC_ID`
at offset 32 of a 64-byte header. The payload (file[64:]) is AES-128-ECB
encrypted with a **static key compiled into libMStarSDK.so**:

    key = <DEVICE_KEY>

Decrypted payload layout: `[16B inner header: 00 00 02 01 ...]`
`[16B "INNER_MSTAR_FILE"]` `[real file content]` `[zero pad to 16]`.

"INNER_MSTAR_FILE" is just an inner-format magic, NOT a second crypto
layer — the content after it is the actual file data (may itself be
binary/wrapped for DRM blobs).

### Files recovered and decrypted

- `/applications/MWB/certificates/bbc_passphrase` (116B) → inner
  plaintext passphrase `<REDACTED_PASSPHRASE>` (BBC iPlayer auth).
- `/certificate/playready/devcerttemplate.dat` (6480B) → UTF-16LE
  PlayReady DEVCERT XML template (Changhong, model HD*****, group
  cert STB, SECURITYLEVEL 2000). Saved as
  `secret/keys/devcerttemplate_dec.xml`.
- `/certificate/playready/priv.dat` (176B, also identical copy in
  `/cusdata/config/certificate/playready/priv.dat`) → 80-byte binary
  blob, still wrapped — PlayReady private key material encrypted by a
  second (provisioning) layer.
- `/cusdata/config/certificate/PLAYREADY25/zgpriv.dat` (160B) →
  64-byte binary blob, same situation.
- Filesystem scan for the magic found exactly these secure-store
  files: the two bbc_passphrase copies, priv.dat x2,
  devcerttemplate.dat x2, zgpriv.dat.

### SFILE struct (from `_DDI_Read_SecureFile` disasm)

- fread of header block; memcmp 32B at buf+32 vs outer magic
- u16 @ buf+0 = header/aux field; fseek END → file size →
  [SFILE+0x10] = payload length = filesize-64 rounded per 16B
- [SFILE+0x14] = data offset; [SFILE+0x1c] = FILE*; crypto flag
  byte @ +0x24, engine/selector @ +0x26, +0x28
- `_FireAesdma` maps SFILE fields → `ST_AES_ParamStruct` and calls
  `DoAES128Decryption`; reads align to 16B AES blocks
- HMAC-SHA256 integrity per file (`%s , hash fail, Inner/Outer`)

### Consequence

The MStar secure-store confidentiality is broken: every
`MSTAR_SECURE_STORE_FILE_MAGIC_ID` file on the device decrypts
offline with the embedded key. Remaining protected material is only
the OP-TEE REE-FS blobs (TEE-encrypted at rest) and the second-layer
wrapping inside PlayReady/Netflix key blobs.

## OP-TEE TA invocation works — provisioning TA read primitive proven

### Client-lib → TA protocol extraction

TA binaries are YCED-encrypted (unreadable offline) BUT their
userspace client libs are plaintext and contain the full protocol.
`libProvCA_optee.so` (UPDLG UpdateLogic CA, v01.00.028e6ca) is the
client for TA `07522077-d3de-4bb3-b9976d393ae179d9`
(file `/applications/optee_armtz/07522077-*.ta`, owns REE-FS dir
`77205207DED3B34BB9976D393AE179D9` with `ulpk.dat`, `potk.dat`,
`K-SoC-Transit`).

Protocol (from disasm):
- `SecureOpen()` → TEEC_InitializeContext("opteearmtz00") +
  TEEC_OpenSession(uuid @ rodata 0x3cb0, LOGIN_PUBLIC)
- `SecureRead(name, nameLen, uint8_t **out, uint32_t *outLen)`:
  builds serialized request via Util_InitBuffer/AppendData
  ([u32 nameLen][name bytes]), invokes helper →
  TEEC_InvokeCommand(session, cmdID, op, retOrigin)
- Command IDs: SECURE_READ=0, SECURE_WRITE=1, SECURE_DELETE=2,
  ON_PROVISION=3, OBJ_CMP=4, INSERT_KEY=7
  (AES_WITH_EXTERN_KEY referenced in strings too)
- SecureRead mallocs the result: response = [u32 dataLen][data]

### Live results (probe `tools/secprobe/provca.c`)

- `SecureOpen -> 1`, `SecureRead(ulpk.dat) -> 1`, **80 bytes**:
  `b9 14 00 00 21 11 01 00 5a 4b 0c 00 07 1d 9e 9a` + 32B blob +
  zeros + 20B trailer (SHA-1-sized). Structured wrapped key blob.
- `SecureRead(K-SoC-Transit) -> 1`, **16 bytes**:
  `35 d3 af 36 2c ea d3 64 da a8 f1 13 06 86 71 05`
- `potk.dat`, `ESNID` → TEEC error -2147352267/-2147352277
  (not in this TA's namespace / protected).

### UUID ↔ TA ↔ REE-FS dir mapping (endianness: dir = UUID with
each 32/16-bit field byte-reversed)

| REE-FS dir | TA file | contents |
|---|---|---|
| 40BE8709FB05E61198930002A5D5C51B | 0987be40-05fb-11e6-98930002a5d5c51b.ta | /certificate/hdcp2_key.bin |
| 77205207DED3B34BB9976D393AE179D9 | 07522077-d3de-4bb3-b9976d393ae179d9.ta | ulpk/potk/K-SoC-Transit |
| C1509299902CCF4F802176721E671D73 | 999250c1-2c90-4fcf-802176721e671d73.ta | Netflix keyLadder, KpeKph |
| A98BFFEDD679CE4AA3C827DCD51D21ED | edef8ba9-79d6-4ace-a3c827dcd51d21ed.ta | ProvisionKeyBox.bin |
| 79F0049A40988642AB92E65BE0885F95 | 79f0049a-4098-8642-ab92e65be0885f95.ta | zgpriv_inter.dat |
| 9A04F07998404286AB92E65BE0885F95 | 9a04f079-9840-4286-ab92e65be0885f95.ta | zgpriv_protected_inter.dat |

### Repeatable method for other TAs

1. Find client lib (strings for uuid:/TEEC_InvokeCommand).
2. Extract UUID + command IDs + request serialization from disasm.
3. dlopen client lib on TV (needs LD_LIBRARY_PATH=/mslib,
   libteec.so present) — or call TEEC_* directly via libteec.so.
4. Soft-float build via tools/dfbtest/build_sf.sh.

Candidate next targets: hdcp2 (libhdcp*.so), PlayReady zgpriv
(libDrmAgent.so has urn:uuid:79f0049a/9a04f079),
ProvisionKeyBox (find client referencing edef8ba9).

## PlayReady TA (9a04f079 / 79f0049a) — client lib fully mapped + key blob exfiltrated to REE

`libplayready_tee.so` (PlayReady 2.5 OP-TEE build, MediaTek AMZ_PTK,
2210 exported symbols) is the client for the zgpriv TAs.
`/Customer/OPTEE_UUID` selects the TA; absent -> default
`9a04f079-9840-4286-ab92e65be0885f95` (the lib fwrite()s this UUID
string to the file on init). UUID `79f0049a-...` also present in
rodata (alternate/default for libplayready_tee vs 3.x variant).

### TEE_InvokeMethod command map (cmdID -> exported wrapper)

| cmd | function |
|---|---|
| 129-134 | Oem_Hal_AllocateRegister/FreeRegister/RegisterCount/GetPreloadedIndex/Initialize/Deinitialize |
| 135-138 | VerifyMessageSignature / SignWithPrivateKey / VerifyOMAC1 / CreateOMAC1 |
| 140-144 | UnwrapKey / WrapKey / GenerateKey / DecryptContent / DecryptContentOpaque |
| 149-150 | LoadPlayReadyRevocationInfo / LoadPlayReadyCrl |
| 151 | ReadPrivateKey (internal, called by Oem_Hal_Initialize) |
| 153-154 | Drm_Reader_DecryptOpaqueEx / Drm_SVP_PolicyReset |
| 175-176 | SecureClock Set/GetTime |
| 320 | TEE_EnableICT |

### Live results (probe tools/secprobe/pr25*.c)

- `Oem_Hal_Initialize()` (no args) -> 0; OPTEE session opens,
  creates `/Customer/OPTEE_UUID` containing `9a04f079-...`.
- `ReadPrivateKey()` -> 1; log: "Read key, filename =
  /certificate/playready/zgpriv.dat — No key in REE, try to read
  internal key" => TA serves the key from its own secure storage.
- Post-init global table @ lib_base+0x140d48 -> 22 preloaded entries;
  first entry = UTF-16 path `/certificate/playready///` followed by
  a contiguous ~512-byte high-entropy blob (no DER/ASN.1 structure)
  = the internal private-key container returned by the TA.
- Saved: secret/keys/playready_internal_key_blob.bin (512B),
  playready_table_dump.bin (16KB context).
- The blob does NOT match the REE zgpriv.dat inner content — it is
  the TA-internal key material (likely still wrapped for use only
  inside the TA; unwrap key never leaves secure world).

### Interpretation

PlayReady private-key ops (sign, unwrap, decrypt) run inside the TA;
key bytes are only exposed as this opaque container. Realistic use:
call Oem_Hal_SignWithPrivateKey / Oem_Hal_UnwrapKey /
Oem_Hal_DecryptContent as a crypto oracle — same model as
mstar.SecureApi. Raw key extraction would require breaking the TA's
internal wrap (HUK-derived) — out of scope.

## HDCP2.2 TA (0987be40) — client libhdcpCA.so fully mapped

`/mslib/libhdcpCA.so` (144KB, `-D TEE_SUPPORT=1`, OP-TEE client for
HDCP2.2) + `/mslib/libhdcp.so` (full HDCP2.2 protocol stack) +
`libhdcp1xCA.so` (HDCP1.x client, separate TA session "opteearmtz00").

### Config: /config/drm/drmkey.ini + /config/hdcp/hdcp2.ini

- HDCP22_RX_KEY_PATH=/certificate/hdcp2_key.bin  (does NOT exist in REE)
- HDCP22_TX_KEY_PATH=/certificate/hdcp2_tx_key.bin (does NOT exist)
- HDCP_RX/TX_KEY_PATH same paths (hdcp2.ini)
- Widevine: /certificate/widevinecenc/KeyBox.bin
- PlayReady paths confirmed: zgpriv.dat / bgroupcert.dat / zgpriv_protected.dat
- Netflix: /certificate/netflix/KpeKph

### Live results (probe tools/secprobe/hdcp*.c)

- `HCS_OpenSession()` -> 1 (success; session to TA 0987be40-...,
  connection name "opteearmtz00")
- `HCS_SecureReadDeviceKey(isRx=1, "/certificate/hdcp2_key.bin")` -> 1,
  log "Finish secure read for HDCP Rx key" — TA serves the key from
  INTERNAL secure storage (file absent in REE, same pattern as
  PlayReady zgpriv).
- `HCS_SecureReadDeviceKey(0, tx path)` -> 0, TEEC error FFFF0008
  "HDCP key is invalid" — no TX key provisioned.
- ~80 EN_HDCP_CMD_* command IDs mapped (ComputeH/L/V/M, DecryptPayload,
  GetEncryptedSessionKey, SetHdcpRxKey, WriteHdcpOpteeRxKey,
  CheckProvisionRxKey, HDMI cipher fill, DSCMB, HDCP1.4 compat...).
- Asserts: RxKeyLength==902, TxKeyLength==445 — key blobs are the
  HDCP-encrypted device key format, consumed opaquely by the TA.
- `g_pfnHDCP22_GetHdcpKey` exported .bss global = callback slot used
  by libhdcp.so (settable from outside; not invoked by SecureRead).

### Interpretation

Like PlayReady, the HDCP2.x private key never exists in plaintext in
REE: the TA reads its internal copy, validates it, and all crypto
(AKE H/L/V/M computation, payload decrypt) runs inside the TA.
Usable as a crypto oracle via HCS_* commands; raw extraction would
require breaking the TA's internal wrap — same ceiling as PlayReady.

## Netflix TA (999250c1) — client libNetflixWebCryptoCARef.so mapped

`/applications/Netflix/lib/libNetflixWebCryptoCARef.so` (8.7KB, Thumb,
build Jun 2 2020 v1.001.0000000) = MStar Netflix WebCrypto DPI.
UUID `common_netflix_ta_uuid` = c1509299-902c-cf4f-8021-76721e671d73
(byte order = TA 999250c1-2c90-4fcf-8021-766e671d73, dir C1509299...).

Exports: MStarNfxTEECa{OpenSession,CloseSession,nfTeeDispatch,
ImportKey,CheckKeyFormat}, Test_MStarNfxTEECa_ImportKey,
TEE_GetHDCP_{1X,2X}_Restriction, C++ MstarWebCryptoDpi::{getInstance,
openTeeSession,closeTeeSession,destroyInstance,preLoadBoundKeys,
loadTeeBaseKey,nfTeeDispatch}.

Command IDs found: 7 (CheckKeyFormat-ish), 30001 ImportKey,
30002 Test_ImportKey. preLoadBoundKeys reads /certificate/netflix/ESNID
then dispatches bound-key loading (keyLadder/KpeKph live INSIDE the TA's
REE-FS dir C1509299 — Netflix provisioning, non-exportable by design).

Live probe (tools/secprobe/nfx.c): dlopen libteec.so first (RTLD_GLOBAL),
then the DPI lib. getInstance() OK, openTeeSession() connects to TA
(log "Connect to OPTee interface"), COpen=1. nfTeeDispatch returns
0xF0000007 (TEEC_ERROR_BAD_PARAMETERS) for cmds 0-10/256/512/30000+ —
params need proper TEEC_Operation serialization (not raw buffers);
needs deeper RE of the dispatch marshaling. Same oracle-only ceiling
as PlayReady/HDCP — and user does not use Netflix anyway.

## DRAM scan for decrypted armfw/optee (memscan2, /dev/mem)

- /dev/mem readable; System RAM = 0x20200000-0x255fffff +
  0x37100000-0x58efffff (all DRAM visible to Linux).
- LX_MEM2 (0x37100000+) contains KL_decrypted plaintext at base plus
  loaded userspace data (opteearmtz00 strings = libs, not OP-TEE OS).
- No OP-TEE OS / NuttX armfw plaintext signature found in scanned
  regions — they likely live in TZAC-protected secure DRAM that
  /dev/mem cannot read, OR are only present transiently in the
  U-Boot malloc buffer between readArmFw/readOptee and the secure
  copy. To capture: interrupt autoboot at U-Boot, run readArmFw +
  readOptee manually, then scan DRAM before bootKL (malloc buffer
  is normal-world DRAM at that point).

## armfw/optee plaintext hunt — NEGATIVE result (secure-world only)

Procedure executed (UART live session, /dev/ttyUSB0 + uart_bridge3.py):
1. Reboot -> spam CR -> U-Boot prompt `<< MStar >>#`.
2. Manual sequence: panel_pre_init; SecureInit (MPOOL=0x200000);
   readArmFw; readOptee; readKL; panel_post_init; bootKL -> Linux OK.
3. Post-boot /dev/mem scans (fast C scanners in tools/secprobe style):
   - ASCII sigs (NuttX/OP-TEE/etc): only library strings, no firmware.
   - ARM-code density (BX LR 0xE12FFF1E / POP{..,pc} histogram):
     hits only in kernel (0x20208xxx), U-Boot image (0x235xxxxx +
     mirror 0x24cxxxxx) — NO armfw/optee-sized code blob anywhere.
   - LX_MEM2 (0x37100000+, 35MB): only KL plaintext + app data.
4. U-Boot malloc staging buffers at 0x24000000-0x24700000 SURVIVED
   boot but contain high-entropy data (H~7.95) = still-encrypted or
   secure-pool content, NOT decrypted firmware.

### Conclusions

- armfw (NuttX core1) and optee (OP-TEE OS) plaintext exists ONLY in
  secure world (TZAC-protected DRAM / secure processor SRAM).
  readArmFw/readOptee do NOT leave a REE-readable plaintext copy —
  unlike readKL which decrypts to normal DRAM because the kernel
  runs in normal world. KL was the exception, not the rule.
- BONUS artifact: full U-Boot image recovered from DRAM
  (analysis/dump/UBOOT_DRAM_0x23500000.bin, 3MB) — contains all
  secure commands (readKL/readArmFw/readOptee/SecureInit/bootKL)
  for offline RE. Command table located via name-string pointers.
- MPOOL secure crypto pool at 0x24000000 (2MB) also dumped
  (analysis/dump/MPOOL_0x24000000.bin) — uniform H~7.95 wrapped
  content (session keys / secure contexts), not plaintext keys.
- armfw staging buffer sample saved (armfw_staging_0x24000000.bin).
