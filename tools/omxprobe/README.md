# OMX offline lifecycle probe

`omxprobe` is an offline model of the OpenMAX IL client lifecycle recovered
from the target libraries.  It deliberately does **not** load, `dlopen`, or
call `libOMX.MStar.so`, and it has no TV transport or device access.

The model verifies the invariant needed by any future headless decoder client:

```text
Loaded -> Idle -> Executing -> Idle -> Loaded
client output buffer -> queued -> FillBufferDone -> client output buffer
```

Input ownership returns through `EmptyBufferDone`.  Output ownership returns
through `FillBufferDone`; the client may queue it again only after that
callback.  Shutdown is rejected while either port owns a queued buffer.

This is a test harness, not a target decoder implementation.  The stock OMX
core has been shown to initialise global MMap/VDEC state, reserve a VDEC
stream, and invoke `MApi_VDEC_EX_Exit` during teardown.  Until an independent
target-safe resource and frame-release contract is demonstrated, executing
the stock core is prohibited.  See
`analysis/video_decoding/OMX_IL.md`.

Build and run the offline tests:

```sh
./build.sh test
```

`./build.sh` creates a static ARM binary; `./build.sh test` runs host-only
tests. The generated binary accepts only `--self-test`. Any other invocation
exits without loading a target library.
