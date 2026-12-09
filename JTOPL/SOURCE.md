# JTOPL: source and version

The OPL2 (YM3812) FM sound chip of LDoom (Doom's music, `LDoom/10cl025`); top level `hdl/jtopl2.v`.

- Origin: https://github.com/jotego/jtopl (`hdl/`, `cfg/jtopl2.yaml`, `cfg/common.yaml`)
- Commit: `da13e94820d037d5818ee9e7701556f9371581b6`.
- Copied unchanged on 2026-12-07. Do not edit these files; put wrappers / changes outside this folder.
- Author: Jose Tejada (jotego). Licence: GPL-3 (`LICENSE`): the sources of a distributed bitstream must be offered.
- The OPL2 build uses the files listed in `jtopl2.yaml` / `common.yaml`; `jtopl2.v` defines `JTOPL2` itself.

## SHA-256 (first 16 hex digits)
```
3972dc9744f6499f  LICENSE
d4b2add7a963fe31  common.yaml
6087d40b1439845e  hdl/jt2413.v
c3242da910b22f80  hdl/jtopl.v
46150f3c01593222  hdl/jtopl2.v
139c45329a0b05fa  hdl/jtopl_acc.v
4ed86ec02e18a08a  hdl/jtopl_csr.v
d894146144f503e9  hdl/jtopl_div.v
2da44aa5d490ac53  hdl/jtopl_eg.v
18472f8675af7610  hdl/jtopl_eg_cnt.v
9f0b0fa20eb8f8e5  hdl/jtopl_eg_comb.v
60751a53fe8ddaca  hdl/jtopl_eg_ctrl.v
0985340d8ebac8d6  hdl/jtopl_eg_final.v
599fc433c8d3745f  hdl/jtopl_eg_pure.v
ec32c202a3909eab  hdl/jtopl_eg_step.v
bf4a7bee0d3757a7  hdl/jtopl_exprom.v
c7b6b3994902c01f  hdl/jtopl_lfo.v
05bae110e49a7105  hdl/jtopl_logsin.v
fafbf45c16f85d50  hdl/jtopl_mmr.v
6c33914185bc267c  hdl/jtopl_noise.v
727eadd90d57d4f5  hdl/jtopl_op.v
0ee7a3ca877b7764  hdl/jtopl_pg.v
167df427b0ba3df8  hdl/jtopl_pg_comb.v
7a192c134c95b338  hdl/jtopl_pg_inc.v
9b5be651c5e75229  hdl/jtopl_pg_rhy.v
e7e4593590ca8ed6  hdl/jtopl_pg_sum.v
c80eceeefbe1a51e  hdl/jtopl_pm.v
b11f99dfece18805  hdl/jtopl_reg.v
376a6a51ac4175e4  hdl/jtopl_reg_ch.v
550e1a29dd8ecd40  hdl/jtopl_sh.v
c0255afde78a5f40  hdl/jtopl_sh_rst.v
3d6008a5f63ddfd3  hdl/jtopl_single_acc.v
9a6d8f28d9e50cfb  hdl/jtopl_slot_cnt.v
802bf7b9f25c9510  hdl/jtopl_timers.v
6d32651681cafb78  hdl/jtopll_mmr.v
64a6861fd82400ae  hdl/jtopll_reg.v
71d97197b56eb9e2  hdl/jtopll_reg_ch.v
9a3a04f28d679a7d  jtopl2.yaml
```
