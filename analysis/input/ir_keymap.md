# IR remote keymap (CHiQ U43H7L, evdev /dev/input/event0)

Full remote dump via `tools/evgrab` (EVIOCGRAB, 2026-12-01).
Remote has 48 buttons + POWER = 49 total. ALL 49 captured.

Per press: `MSC code=4 value=<scancode>` then `KEY code=<keycode> value=1/2/0`.
Scancodes are sequential 0x40bf00..0x40bf5f — one per physical button,
stable across captures. Keycode = Linux input code consumed by stock tvos.

| scancode dec | scancode hex | keycode | Linux name   | likely button        |
|--------------|--------------|---------|--------------|----------------------|
| 4243200 | 0x40bf00 | 11  | KEY_0        | digit 0              |
| 4243201 | 0x40bf01 | 2   | KEY_1        | digit 1              |
| 4243202 | 0x40bf02 | 3   | KEY_2        | digit 2              |
| 4243203 | 0x40bf03 | 4   | KEY_3        | digit 3              |
| 4243204 | 0x40bf04 | 5   | KEY_4        | digit 4              |
| 4243205 | 0x40bf05 | 6   | KEY_5        | digit 5              |
| 4243206 | 0x40bf06 | 7   | KEY_6        | digit 6              |
| 4243207 | 0x40bf07 | 8   | KEY_7        | digit 7              |
| 4243208 | 0x40bf08 | 9   | KEY_8        | digit 8              |
| 4243209 | 0x40bf09 | 10  | KEY_9        | digit 9              |
| 4243210 | 0x40bf0a | 28  | KEY_ENTER    | OK / enter           |
| 4243211 | 0x40bf0b | 365 | KEY_EPG      | EPG / guide          |
| 4243215 | 0x40bf0f | 73  | KEY_KP9      | **settings/params**  |
| 4243216 | 0x40bf10 | 113 | KEY_MUTE     | mute                 |
| 4243217 | 0x40bf11 | 63  | KEY_F5       | **P.MODE** (picture) |
| 4243218 | 0x40bf12 | 116 | KEY_POWER    | POWER (works under grab!) |
| 4243220 | 0x40bf14 | 79  | KEY_KP1      | **SOURCE** (WebUI Source/Home) |
| 4243221 | 0x40bf15 | 468 | KEY_FN_F3    | **MENU / TTX**        |
| 4243222 | 0x40bf16 | 358 | KEY_INFO     | info                 |
| 4243224 | 0x40bf18 | 395 | KEY_LIST     | list                 |
| 4243225 | 0x40bf19 | 103 | KEY_UP       | arrow up             |
| 4243226 | 0x40bf1a | 115 | KEY_VOLUMEUP | vol +                |
| 4243227 | 0x40bf1b | 402 | KEY_CHANNELUP| ch +                 |
| 4243228 | 0x40bf1c | 466 | KEY_FN_F1    | **I/II (trick play)**|
| 4243229 | 0x40bf1d | 108 | KEY_DOWN     | arrow down           |
| 4243230 | 0x40bf1e | 114 | KEY_VOLUMEDOWN| vol -               |
| 4243231 | 0x40bf1f | 403 | KEY_CHANNELDOWN| ch -               |
| 4243264 | 0x40bf40 | 158 | KEY_BACK     | **backspace**        |
| 4243268 | 0x40bf44 | 174 | KEY_EXIT     | **back**             |
| 4243270 | 0x40bf46 | 105 | KEY_LEFT     | arrow left           |
| 4243271 | 0x40bf47 | 106 | KEY_RIGHT    | arrow right          |
| 4243272 | 0x40bf48 | 119 | KEY_PAUSE    | pause                |
| 4243274 | 0x40bf4a | 398 | KEY_RED      | red button (confirmed)|
| 4243275 | 0x40bf4b | 399 | KEY_GREEN    | green button (confirmed)|
| 4243276 | 0x40bf4c | 400 | KEY_YELLOW   | yellow button (confirmed)|
| 4243277 | 0x40bf4d | 401 | KEY_BLUE     | blue button (confirmed)|
| 4243278 | 0x40bf4e | 159 | KEY_FORWARD  | >>                   |
| 4243279 | 0x40bf4f | 168 | KEY_REWIND   | <<                   |
| 4243280 | 0x40bf50 | 82  | KEY_KP0      | **Prime Video app**  |
| 4243283 | 0x40bf53 | 167 | KEY_RECORD   | record               |
| 4243284 | 0x40bf54 | 128 | KEY_STOP     | stop                 |
| 4243285 | 0x40bf55 | 109 | KEY_PAGEDOWN | **YouTube app**       |
| 4243286 | 0x40bf56 | 86  | KEY_102ND    | **>>\| next track**  |
| 4243287 | 0x40bf57 | 207 | KEY_PLAY     | play                 |
| 4243288 | 0x40bf58 | 104 | KEY_PAGEUP   | **Netflix app**      |
| 4243289 | 0x40bf59 | 89  | KEY_RO       | **\|<< prev track**  |
| 4243290 | 0x40bf5a | 392 | KEY_AUDIO    | **S.MODE** (sound)   |
| 4243293 | 0x40bf5d | 469 | KEY_FN_F4    | **USB**              |
| 4243295 | 0x40bf5f | 471 | KEY_FN_F6    | **Browser app**      |

## Key facts

- **POWER is bindable**: delivered via evdev (KEY_POWER), grab blocks the
  stock power-off — TV stayed on during test.
- Missing scancode slots (0x40bf12..0x40bf5e gaps): either unused remote
  codes or buttons emitting different keycodes — none observed.
- RESOLVED app hotkeys: Netflix=KEY_PAGEUP(104), YouTube=KEY_PAGEDOWN(109),
  Browser=KEY_FN_F6(471), Prime Video=KEY_KP0(82). Still unlabeled:
  KEY_KP9, KEY_RO, KEY_102ND, KEY_FN_F1/F3/F4, KEY_F5, KEY_LIST.
- Bind recommendation: **keycode as primary key**, scancode as ID/debug.

## Stock function names (from /cusdata/config/ir/mufirkeymap)

tvos translates Linux keycode -> MVK_* action via mufirkeymap:

| keycode | MVK action | remote button |
|---|---|---|
| KEY_POWER 116 | MVK_POWER | power |
| KEY_MUTE 113 | MVK_MUTE | mute |
| KEY_PLAY 207 | MVK_PLAY | play |
| KEY_PAUSE 119 | MVK_PAUSE | pause |
| KEY_STOP 128 | MVK_STOP | stop |
| KEY_RECORD 167 | MVK_RECORD | record |
| KEY_REWIND 168 | MVK_BACKWARD | << |
| KEY_RO 89 | MVK_PREVIOUS | |<< |
| KEY_102ND 86 | MVK_NEXT | >>| |
| KEY_FORWARD 159 | MVK_FORWARD | >> |
| KEY_INFO 358 | MVK_INFO | info |
| KEY_EPG 365 | MVK_EPG | EPG |
| KEY_FN_F3 468 | **MVK_TTX** (teletext!) | "SOURCE" btn = TTX, NOT source list |
| KEY_BACK 158 | MVK_CHANNEL_RETURN | backspace |
| KEY_KP1 79 | MVK_MIX (WebUI Source/Home) | MENU btn |
| KEY_KP9 73 | MVK_UPDATE (QMenu) | settings gear |
| digits 2-11 | MVK_NUM_* | 0-9 |
| KEY_ENTER 28 | MVK_SELECT | OK |
| arrows 103-108 | MVK_UP/DOWN/LEFT/RIGHT | dpad |
| KEY_PAGEUP 104 | MVK -> Netflix app | Netflix btn |
| KEY_PAGEDOWN 109 | MVK -> Youtube app | YouTube btn |
| KEY_VOLUMEUP 115 / DOWN 114 | MVK_VOLUME_PLUS/MINUS | vol |
| KEY_CHANNELUP 402 / DOWN 403 | MVK_CHANNEL_PLUS/MINUS | ch |
| KEY_RED..BLUE 398-401 | MVK_RED/GREEN/YELLOW/BLUE | colors |
| KEY_F5 63 | MVK_REVEAL | P.MODE |
| KEY_LIST 395 | MVK_CHANNEL_LIST | list |
| KEY_AUDIO 392 | MVK_AUDIO | S.MODE |
| KEY_FN_F1 466 | MVK_MTS | I/II (audio track) |
| KEY_KP0 82 | MVKP_CUSTOMER97 | Prime Video btn |
| KEY_FN_F4 469 | MVKP_PIP | USB btn |
| KEY_FN_F6 471 | MVK_BROWSER | Browser btn |

NOTE: "SOURCE" button = TTX (teletext) - "Non disponible" on non-TV
sources is NORMAL stock behavior, not a bug.
