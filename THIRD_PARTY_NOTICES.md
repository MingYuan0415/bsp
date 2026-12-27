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
