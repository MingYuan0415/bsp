# Third-Party Component Notices

`XPowersLib/` is a vendored source snapshot of
[Lewis He's XPowersLib](https://github.com/lewisxhe/XPowersLib), licensed under
MIT. The upstream version is declared as 0.3.4 and pinned at commit
`17132a58605034281a47c4015f0d4fe08de5ac57` (2026-11-09). This directory keeps
that commit's `src/` and `LICENSE`; examples, datasheets and CI files are not
included, no semantic patch has been applied to the upstream source, and line
endings were normalized to LF per this repository's rules when committed.

Do not modify code in that directory except for version upgrades or an
explicitly recorded upstream patch. Board adaptation, I2C callbacks, error
mapping and resource lifecycle all live in
`waveshare/common/mt_axp2101.cpp`.

The full MIT license text is in `XPowersLib/LICENSE`; distributing this
snapshot must also retain the copyright and license notices in its source
files.

The CO5300 initialization table in
`espressif/esp-mosaico/board_display.c` is adapted from
[Espressif ESP-Mosaico BSP](https://github.com/esp-mosaico/esp-mosaico-bsp)
0.2.1, `components/esp-mosaico-bsp/onboard/display.c`, copyright 2026
Espressif Systems (Shanghai) CO LTD. The modified sequence leaves the
panel dark until the first display commit. The Apache License 2.0 is
included in `espressif/esp-mosaico/LICENSE.Apache-2.0`.
