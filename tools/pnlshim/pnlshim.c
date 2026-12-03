/* PNL shim: neutralize panel ioctls for display bring-up.
 * Panel timing is already set by U-Boot panel_pre_init.
 * All functions return 0 (success-ish) and touch no kernel state.
 * NO output-buffer writes: arg conventions are unverified and wrong
 * writes corrupt the heap (observed: free(): invalid pointer).
 * Build: gcc -shared -fPIC -mfloat-abi=soft -nostdlib (ld.so 2.18
 * rejects hard-float-flagged libs -> "internal error"). */
int PNLOpen() { return 0; }
int PNLRegisterToUtopia() { return 0; }
int PNLClose() { return 0; }
int MApi_PNL_Exit() { return 0; }
int MApi_PNL_GetDstInfo() { return 0; }
int MApi_PNL_IOMapBaseInit() { return 0; }
int MApi_PNL_GetStatusEx() { return 0; }
int MApi_PNL_GetOutputInterlaceTiming() { return 0; }
int MApi_PNL_Get_TCON_Capability() { return 0; }
int MApi_PNL_GetOSDHWTraining_Status() { return 0; }
int MApi_PNL_CalExtLPLLSETbyDClk() { return 0; }
int MApi_PNL_SetExt_LPLL_Type() { return 0; }
int MApi_PNL_Init() { return 0; }
int MApi_PNL_Init_MISC() { return 0; }
int MDrv_PNL_CalculateLPLLSETbyDClk() { return 0; }
int MDrv_PNL_SetOSDCOutputType() { return 0; }
int MDrv_PNL_VBY1_Hardware_TrainingMode_En() { return 0; }
int MHal_PNL_Get_Loop_DIV() { return 0; }
int MHal_PNL_Get_LPLL_LoopGain() { return 0; }
int MApi_Pnl_Get_LPLL_Type() { return 51; } /* stock dmesg: eLPLL_Type=51 */

/* g_IPanel is NOT panel data: it is a 29-entry vtable of function
 * pointers (MHal/MApi PNL gamma/enable/timing helpers) that
 * libapiXC calls indirectly. Zeroed entries -> calls to NULL -> segv.
 * Point every slot at a generic success stub; slot 16 is NULL in the
 * original too. */
static int pnl_vstub(void) { return 0; }
void *g_IPanel[29];
__attribute__((constructor)) static void pnl_vtable_init(void)
{
    int i;
    for (i = 0; i < 29; i++) g_IPanel[i] = (i == 16) ? 0 : (void *)pnl_vstub;
}
