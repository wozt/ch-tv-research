# Enumerated Amazon MStar Branch Tips

Enumerated with `git ls-remote --heads` on 2026-12-06. “Enumerated” means
the public ref and immutable tip were recorded; only the default branch of
each local sparse clone was materialised for file-level analysis. No branch
is claimed to have been fully audited merely because it appears below.

## T31 — 24 branches

`2-series` `4a3c53cd06a9d6ca6b218f16815d03473f6f2c32`; `4-series`
`f0076d703b60106a3e3927c521e5169601df7099`; `hisense_u6_series`
`15c8230ad96e828823e716ae1287291d08825fa4`; `insignia_4k_uhd`
`d0011b595354dbb8da1671b61d880a683a4d8873`; `jvc_4k_uhd_smart_tv`
`3c51eaae6c7699ecec2765833138b59ca3fc68a0`; `jvc_smart_tv_4k`
`441f8170b791aab10a0d143d8be1f8622c25665d`; `jvc_smart_tv_4k_hdr10`
`d895ac45717ad487ab3255ec4b8c9ac4ac2f7c74`; `nokia_smart_tv`
`aee8f6115c750b265da343b32ad4d5569c605b56`; `ok_4k_uhd`
`1b4de955044bd41b47feed35314e6e9aa59c47b6`; `omni_qled_43_50_55`
`657b7a4046b01fd399946c4e261f06cee072d6aa`; `omni_qled_65_75`
`989be5c9eecaf1abd26a31cae99dc8ecd38950a6`; `omni_series`
`7c689c46c3a2b5112e3382fad7afe2bae3fc262f`; `panasonic_mx800`
`112c7094212f5500cb33c7c8b80d001460162aed`; `pioneer_4k_uhd`
`f578feddb9a35c1da25700c151bba8e150814aed`; `polaroid_4k_uhd`
`4b5b359d48212aed317a70fa39149f4711328054`; `tcl_qled`
`89e7b253ae51572b18a5214f37665eb99c2f9808`; `toshiba_2021`
`46d62e5d339d2a503c7727ab90fffacc58cfa5dc`; `toshiba_2022`
`05bfb127d8c055f3d447f01ea528acc159a663fc`; `toshiba_insignia`
`6e31c883ce37daa3b9015c71c880e5c2a93f780d`; `toshiba_m550`
`ca05a17f645791a09ef0b68d040affb180e31a9f`; `toshiba_smart_tv`
`a865deaf02be90ff67d13240bb7435f7960aad3b`; `toshiba_v35`
`ed2f5562892c5ca1367a6c638decf22d610854bd`; `xiaomi_redmi_2024`
`41f5db6d2860fd324baa7495b4f0687dcb24de4e`; `xiaomi_f2`
`b5188a9f83fe9f8f27e32689cb1810055725a6d2`.

## Neighbour trees

- T22 default `5254e59183c97588fce38cb64624997c0ec9bb47`; other public tips:
  `b08b067c71f430d4415f2c684c47fb18ff20dde2`,
  `a51e8e2f01d6b01c5448070c2a584021bf2ced97`,
  `12b2825dfea32ebfcb717097837e5eaae2fdca62`,
  `5592f150c21d0f4055dfeb5d1e9f07187098f20c`,
  `c5bc15bb60d1c8526ceea6ebd3a4fe0721afde87`,
  `9673600769e7a3a366ed2a653efe08f38276ab23`,
  `ebe161beb759cd631aa47e26c9a354637d05e80f`.
- T1 default `30772ada19cadc785c896987c13c026a830b95f6`; Toshiba tip
  `e0c74bd8a6bc2a379e7667d3a7a66f1a588e487e`.
- MT9022 default `9db4e2b014687566265b94af76b0324135092c74`; other tips
  `abf503c21c25cee58f8595fd92b741c57db0081b` and
  `5e9bb0c6b8a5acd1a44305652d8a4192e1711b0a`.

## Historical multimedia trees (Dec. 8)

The following non-Amazon trees were enumerated for the focused multimedia
search. They were not placed on the implementation dependency path.

- Toysoft/mstar: only `master`,
  `5d447aa5b54b60ede27d5fda42d481efa4b10ff8`. The materialised local tree
  contains proprietary/confidential-labelled Chakra player material and is
  ignored.
- hradec/mstar6a918: only `master`,
  `099211277c4144601cde1bee4aa751de185e6b2b`. The materialised local tree is
  an historical Napoli kernel/MBoot tree with proprietary-labelled headers and
  is ignored.
- The catalogue also recorded metadata-only exclusions rather than cloning
  them: Yi Hack MStar `d74b11e5fb63bb7ceb6002c525122f081471b1c8`, Project
  Macaw `3da147d213beaaea7e30cef99d99dcd8a0f4c5fe`, and Android bootable MStar
  `25fbfedaad370ab6b8fe4e22cae1a49c43b91d21`. Their reasons and direct links
  are in `analysis/research/multimedia-source-catalog.md`.
