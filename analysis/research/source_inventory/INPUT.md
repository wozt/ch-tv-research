# Input and Remote-Control Sources

T31 includes `drivers/mstar2/drv/ir/`, `ir_mirc/`, `gpio/`, `iic/`, and
standard Linux HID/input support. These are source candidates for MStar IR
protocol decoding, keymaps, GPIO buttons, and peripheral wiring.

The CHiQ remote code table, IR receiver choice, Bluetooth stack, and physical
button wiring have not been matched to a public board DTS or configuration.
Confidence: **strong driver-family match, board configuration not found**.
