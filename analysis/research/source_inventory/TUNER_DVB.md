# Tuner, DVB, and Transport-Stream Sources

The target contains VDEC/DMX-facing APIs and TVOS receiver functionality, but
the reviewed T31 public source snapshot has not yet yielded an exact CHiQ
tuner, demodulator, or TSP implementation match. Generic Linux DVB sources
are not sufficient evidence for MStar proprietary transport paths.

Status: **not found for target-specific source**. Future work must correlate
stock device nodes, kallsyms, module imports, and board hardware before
assigning a source candidate.
