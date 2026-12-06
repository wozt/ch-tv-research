# Video Decode and Transport Sources

The target's `libvdplayer.so`, `libapiVDEC.so`, and `utpa2k.ko` remain the
best evidence for its decoder behaviour. The public T31 tree provides Utopia
and MStar kernel driver context, but no exact target HVD/MVD/VDEC userspace
implementation has been confirmed.

Target static analysis establishes that the constructor invokes VDEC controls
then `MApi_VDEC_EX_Init`; dynamic allocation is mediated by HVD/MVD callback
paths in `utpa2k.ko`, using internal main/backward buffer classes rather than
arbitrary userspace CMA pool IDs. This explains why a guessed CMA allocation
cannot resolve the ES Reader timeout.

The public source strengthens the allocation-side model, but it does not yet
recover the target VPU shared/control-memory registration or synchronisation
sequence. V2 frame acquisition/release and GPU interoperation stay static-only
research. Confidence: **partial source plus strong target-binary evidence**.
