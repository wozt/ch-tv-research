# Remote-control surface audit

## Result

No verified LAN WebUI command injects a SRAF key event into the television.
The GTK client therefore does not transmit guessed TCP/3697 key frames. It can,
however, display a bundled visual reference and invoke already-discovered
Home Assistant `script.changhong_*` entities behind an explicit enable gate and
per-click confirmation.

## Evidence

- `analysis/appfs/sraf/config/KeyMapping.xml` lists SRAF key codes for arrows,
  return/back, homepage, media, colour keys, and numeric keys.
- The WebUI command table contains `OpenApp`, `OpenNativeUI`,
  `ReturnToInputSource`, and `SetInputSource`, but no key-injection command.
- The WebUI binary imports `APM_InjectInputEventToApp` as a local application/
  IPC capability; static evidence does not show it registered as a TCP/3697
  command.
- `Sraf OpenBrowser` is a local app/native bridge, not evidence of a desktop
  remote-control endpoint.

## GUI policy

The `Remote` tab's image is a UI overlay, not a new TV protocol. Only entity IDs
returned by the local Home Assistant `GET /api/states` discovery are accepted;
each click requires the Home Assistant gate and a confirmation dialog. The
`Apps` and `Sources` tabs expose only fixed, reversible WebUI actions after an
explicit checkbox and confirmation.
Arbitrary deep links, native-UI strings, key events, shell commands, and exploit
payloads are not accepted.

## Bundled visual reference

`assets/chiq-u43h7lx-remote.png` is a cropped, locally stored reference image
from the [Emerx CHiQ replacement-remote page](https://www.emerx.eu/chiq-u43h7lx-replacement-remote-control-of-a-different-appearance/).
It is not asserted to be the exact U43H7L handset. The GTK client places
approximate hit areas over the printed keys; the image is split into three
horizontal slices by default and can be laid out as 1–5 slices. Slice
boundaries are group-aware and intentionally unequal, so they fall in the
gaps between key clusters rather than through a button. The narrow oblique
transport keys at the bottom have separate small hit areas. Hovering a mapped
key highlights it, while missing Home Assistant entities simply produce no
active hit area. The original downloaded image is retained
as `assets/chiq-u43h7lx-remote-reference.jpg` for provenance.
