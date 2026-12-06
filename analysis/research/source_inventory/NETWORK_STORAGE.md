# Network and Storage Sources

Relevant T31 drivers include `mmc`, `fcie`, `sdmmc`, `nand`, `flash`, `emac`,
`gmac`, `noe`, `mt76x8`, `sdio`, `usb`-adjacent kernel support, and MStar
eMMC headers. They provide source-level references for the SoC storage and
network controller families.

The CHiQ uses eMMC, but the retained stock evidence does not establish its
exact controller revision, Wi-Fi module, Ethernet PHY, or firmware blobs.
No source in this inventory should be used to alter partitions, flash media,
or network firmware. Confidence: **strong family match; board-specific
configuration unknown**.
