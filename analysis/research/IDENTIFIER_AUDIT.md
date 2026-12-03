# Identifier audit

The current working tree omits the full device serial and the local IP
addresses. A search of the current files found no copy of the removed serial.

The serial was present in committed history in:

- commit `e02e57a18d10bbb109084f629a1238b9197724e2` (`Record exact firmware portal lookup`)
- historical `findings.md` at the firmware-portal lookup entry

The history was **not rewritten**. Anyone publishing this repository should
consider the old commit public and use the hosting provider's documented
history-redaction process only with explicit approval. No device ID or MAC
address match was found by the same search.
