# Network and Storage Sources

Relevant T31 drivers include `mmc`, `fcie`, `sdmmc`, `nand`, `flash`, `emac`,
`gmac`, `noe`, `mt76x8`, `sdio`, `usb`-adjacent kernel support, and MStar
eMMC headers. They provide source-level references for the SoC storage and
network controller families.

The CHiQ uses eMMC. Its historical hardware record identifies the wireless
adapter as a USB RTL8761BU device (`wlan0`, `ap0`, `p2p0`), not the T31
vendor `mt76x8` WLAN source. The latter is therefore a vendor comparison,
not a source candidate for the target Wi-Fi device. The retained stock
evidence still does not establish the exact eMMC controller revision,
Ethernet PHY, or wireless firmware.
No source in this inventory should be used to alter partitions, flash media,
or network firmware. Confidence: **strong family match; board-specific
configuration unknown**.
