# Input and Remote-Control Sources

T31 includes concrete IR C/header code in `drv/ir_mirc/`: `ir_core.c`,
`mstar_ir.c`, dynamic configuration parsing, and keymaps including
`keymap-changhong-tv.c` and `keymap-mstar-tv.c`. GPIO and I2C implementations
are `drv/gpio/mdrv_gpio{,_io}.c` and `drv/iic/mdrv_iic{,_io}.c`. These are
source candidates for MStar IR protocol decoding, keymaps, GPIO buttons, and
peripheral wiring.

The CHiQ remote code table, IR receiver choice, Bluetooth stack, and physical
button wiring have not been matched to a public board DTS or configuration.
Confidence: **strong driver-family match, board configuration not found**.
