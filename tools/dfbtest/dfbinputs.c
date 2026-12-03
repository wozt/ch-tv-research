#include <stdio.h>
#include <stdlib.h>
#include <directfb.h>

static DFBEnumerationResult cb(DFBInputDeviceID id, DFBInputDeviceDescription desc, void *data) {
    printf("id=0x%x type=0x%x caps=0x%x keycode[%d..%d] axis=%d btn=%d name='%s' vendor='%s'\n",
           id, desc.type, desc.caps, desc.min_keycode, desc.max_keycode,
           desc.max_axis, desc.max_button, desc.name, desc.vendor);
    return DFENUM_OK;
}

int main(int argc, char **argv) {
    IDirectFB *dfb = NULL;
    DFBResult r;
    r = DirectFBInit(&argc, &argv);
    if (r) { fprintf(stderr, "DirectFBInit: %s\n", DirectFBErrorString(r)); return 1; }
    r = DirectFBCreate(&dfb);
    if (r) { fprintf(stderr, "Create: %s\n", DirectFBErrorString(r)); return 1; }
    r = dfb->EnumInputDevices(dfb, cb, NULL);
    printf("EnumInputDevices -> %s\n", DirectFBErrorString(r));
    dfb->Release(dfb);
    return 0;
}
