/* Small compatibility shims for the self-spawned OMX probe.
 * Keep this library dependency-free: it is preloaded only in our process. */

int IsSupportDIPMFDec(void)
{
    /* The probe decodes through the ordinary VDEC path and deliberately does
       not initialise XC/display state. Absence of DIPMF decoding support is
       the conservative answer and matches the stock behavior when no XC
       instance exists. */
    return 0;
}
