# Constructor Source Inventory

This directory records public, legally available source trees and their
relationship to the CHiQ U43H7L stock firmware. It is a static-research
index: it does not authorise building, flashing, booting, or replacing any
component.

The primary reference is Amazon's public `android_kernel_mstar_t31` source
release. It contains M7322 board support, Linux 4.9.44, Supernova/Utopia2K
configuration, and MStar driver families. The stock CHiQ kernel is likewise
Linux 4.9.44+; its exact board/product configuration remains unconfirmed.
Every entry therefore states a
confidence level rather than assuming binary identity.

## Local third-party trees

Third-party trees are local-only under `analysis/sdk/` and are excluded by
`.gitignore` and the public-release rules. They must never be copied into the
GitHub publication tree.

| Local directory | Upstream repository | Scope |
| --- | --- | --- |
| `analysis/sdk/amazon-mstar-t31/` | `Amazon-OSS-Kernels/android_kernel_mstar_t31` | Primary M7322/Linux 4.9 reference |
| `analysis/sdk/amazon-mstar-t22/` | `Amazon-OSS-Kernels/android_kernel_mstar_t22` | Nearby MStar TV generation comparison |
| `analysis/sdk/amazon-mstar-t1/` | `Amazon-OSS-Kernels/android_kernel_mstar_t1` | Older MStar TV comparison |
| `analysis/sdk/amazon-mstar-mt9022/` | `Amazon-OSS-Kernels/android_kernel_mstar_mt9022` | Later MStar/MediaTek TV comparison |
| `analysis/sdk/hradec-mstar6a918/` | `hradec/mstar6a918` | Historical Napoli kernel/MBoot headers; no user-space decoder client |
| `analysis/sdk/toysoft-mstar/` | `Toysoft/mstar` | Historical Chakra player source, proprietary-labelled and analysis-only |

See [SOURCE_INVENTORY.md](SOURCE_INVENTORY.md) for immutable revisions and
[HARDWARE_SUPPORT_MATRIX.md](HARDWARE_SUPPORT_MATRIX.md) for confidence
levels. Topic reports are deliberately separated so new evidence can be
added without turning a source match into an implementation claim.
The recorded remote refs and which branches were actually materialised are in
[BRANCHES.md](BRANCHES.md).

The two historical trees added on December 8, 2026 are intentionally ignored
as third-party material. Their source files carry MStar proprietary/confidential
notices or have no declared redistribution licence; no portion is a project
dependency or public-release input. The focused result is in
[External Multimedia Source Catalogue](../multimedia-source-catalog.md).

## Confidence vocabulary

- **Exact confirmed**: an artifact is byte-identical or independently proven
  to be built from the cited source.
- **Strong match**: target ABI, symbols, configuration, and implementation
  agree, with a known version difference.
- **Nearby variant**: same family or interface, but a different SoC, board,
  kernel, or product release.
- **Header/configuration only**: useful declaration or build evidence without
  an implementation match.
- **Not found**: no public source identified in the reviewed trees.
