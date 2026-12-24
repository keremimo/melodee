# Origin of firmware/hal/ble_rf_tables.h

Radio start-up values captured (through the Melodee project's `tools/ble_rf_capture.py`, run in an emulator) from
M-VAVE's official FM-1 V15 firmware, then repacked into a different format. Taken into VintageS from
https://github.com/keremimo/melodee (1.6.1).

Source image: `sdk/firmware/FM-1_015.fwsc` in https://github.com/m-vave/fm1_open
SHA-256 `db1642b2b6fa5c2cccb11ffd13878068bb28601678d3644049f99dc40e7edb8a`

That repository's THIRD_PARTY.md states that M-VAVE distributes this recovery image under the Apache License 2.0
(copy: `Apache-2.0.txt`), and that components carrying their own notices keep those terms.
Copyright (c) 2026 珠海笙科智能科技有限公司 (M-VAVE), and the respective component owners (JieLi).
The values here are modified in form (extracted and repacked). No endorsement by M-VAVE or JieLi is implied.

Include this file and `Apache-2.0.txt` with every binary release.
