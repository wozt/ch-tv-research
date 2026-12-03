#!/usr/bin/env python3
"""Generate tv_boot_report.html from tv_boot_report.tsv.

Usage: python3 build_boot_report.py
Re-run after editing the TSV to regenerate the page.
"""

import csv
import html
from collections import Counter, OrderedDict
from pathlib import Path

HERE = Path(__file__).resolve().parent
TSV = HERE / "tv_boot_report.tsv"
OUT = HERE / "tv_boot_report.html"

STATUS_ORDER = ["CONFIRM", "PENDING", "WARN", "INFO", "FAIL"]
STATUS_COLOR = {
    "CONFIRM": ("#1a7f37", "#dafbe1"),
    "PENDING": ("#9a6700", "#fff8c5"),
    "WARN":    ("#bc4c00", "#ffebe0"),
    "INFO":    ("#0969da", "#ddf4ff"),
    "FAIL":    ("#cf222e", "#ffebe9"),
}


def load_rows():
    with TSV.open(newline="", encoding="utf-8") as f:
        rows = list(csv.DictReader(f, delimiter="\t"))
    sections = OrderedDict()
    for r in rows:
        sections.setdefault(r["section"], []).append(r)
    return sections


def badge(status):
    fg, bg = STATUS_COLOR.get(status, ("#57606a", "#eaeef2"))
    return (
        f'<span class="badge" style="color:{fg};background:{bg}">'
        f"{html.escape(status)}</span>"
    )


# Tabs: logical grouping of the TSV sections
TABS = OrderedDict([
    ("Overview", ["Related findings", "Incident/Recovery"]),
    ("Boot & system", ["Boot chain", "Hardware", "Kernel/OS", "Rootfs mounts", "UART/console", "Process supervisor"]),
    ("Storage & firmware", ["Storage", "Storage misc", "Firmware/Update", "Security", "Security notes"]),
    ("Software & services", ["Services", "Apps", "Network", "Inputs/IR"]),
    ("Mods & tooling", ["Persistence/Mods", "Local tools"]),
])


def render(sections):
    counts = Counter(r["status"] for rows in sections.values() for r in rows)
    total = sum(counts.values())
    chips = "".join(
        f'<span class="chip" style="color:{STATUS_COLOR[s][0]};border-color:{STATUS_COLOR[s][0]}">'
        f"{counts.get(s, 0)} {s}</span>"
        for s in STATUS_ORDER if counts.get(s)
    )

    # section-to-tab mapping (orphan sections -> last tab)
    tab_of = {}
    for tab, names in TABS.items():
        for n in names:
            tab_of[n] = tab
    orphan_tab = list(TABS)[-1]

    def section_html(name, rows):
        trs = "".join(
            "<tr>"
            f"<td class='item'>{html.escape(r['item'])}</td>"
            f"<td>{html.escape(r['detail'])}</td>"
            f"<td>{badge(r['status'])}</td>"
            f"<td class='ev'>{html.escape(r['evidence'])}</td>"
            "</tr>"
            for r in rows
        )
        return (
            f'<section><h2>{html.escape(name)} '
            f"<span class='count'>{len(rows)}</span></h2>"
            f"<table><thead><tr><th>Item</th><th>Detail</th>"
            f"<th>Status</th><th>Evidence (log)</th></tr></thead>"
            f"<tbody>{trs}</tbody></table></section>"
        )

    panes, buttons = [], []
    for ti, (tab, names) in enumerate(TABS.items()):
        sec_names = [n for n in names if n in sections]
        sec_names += [n for n in sections if tab_of.get(n, orphan_tab) == tab and n not in names]
        if not sec_names:
            continue
        inner = "".join(section_html(n, sections[n]) for n in sec_names)
        panes.append(f'<div class="pane" id="tab-{ti}"{" hidden" if ti else ""}>{inner}</div>')
        buttons.append(
            f'<button class="tabbtn{" active" if ti == 0 else ""}" data-tab="tab-{ti}">'
            f"{html.escape(tab)}</button>"
        )

    return f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<title>CHiQ U43H7L — analysis report</title>
<style>
 body{{font-family:system-ui,sans-serif;max-width:1200px;margin:2rem auto;padding:0 1rem;color:#1f2328;background:#f6f8fa}}
 h1{{font-size:1.6rem}} h2{{font-size:1.15rem;margin-top:2rem;border-bottom:2px solid #d0d7de;padding-bottom:.3rem}}
 .count{{color:#57606a;font-weight:normal;font-size:.8rem}}
 .chips{{margin:.8rem 0}} .chip{{display:inline-block;padding:.15rem .6rem;border:1px solid;border-radius:1rem;margin-right:.4rem;font-size:.85rem}}
 table{{border-collapse:collapse;width:100%;background:#fff;border:1px solid #d0d7de}}
 th,td{{text-align:left;padding:.4rem .6rem;border-bottom:1px solid #d8dee4;font-size:.88rem;vertical-align:top}}
 th{{background:#f0f3f6}}
 .item{{font-weight:600;white-space:nowrap}}
 .ev{{color:#57606a;font-family:ui-monospace,monospace;font-size:.78rem;white-space:nowrap}}
 .badge{{padding:.1rem .5rem;border-radius:.7rem;font-size:.75rem;font-weight:600;white-space:nowrap}}
 .meta{{color:#57606a;font-size:.85rem}}
 .tabbar{{display:flex;gap:.4rem;margin:1.2rem 0 .6rem;flex-wrap:wrap}}
 .tabbtn{{padding:.45rem 1rem;border:1px solid #d0d7de;border-radius:.6rem .6rem 0 0;background:#eaeef2;color:#1f2328;font-size:.95rem;cursor:pointer}}
 .tabbtn.active{{background:#fff;border-bottom-color:#fff;font-weight:600}}
 .tabbtn:hover{{background:#ddf4ff}}
</style></head><body>
<h1>CHiQ U43H7L — analysis report</h1>
<p class="meta">Sources: <code>analysis/tv_boot.log</code> (UART 115200) ·
TSV: <code>tv_boot_report.tsv</code> · generated by <code>build_boot_report.py</code> ·
{total} entries</p>
<figure><img src="schematics/schematics_wirering.png" alt="UART wiring schematic"
style="max-width:100%;border:1px solid #d0d7de;border-radius:6px">
<figcaption class="meta">UART wiring: HDMI2 pin2 = TV TX → adapter RX, pin14 = TV RX ← adapter TX, pin17 = GND — 115200 8N1</figcaption></figure>
<div class="chips">{chips}</div>
<div class="tabbar">{''.join(buttons)}</div>
{''.join(panes)}
<script>
document.querySelectorAll('.tabbtn').forEach(b=>b.onclick=()=>{{
  document.querySelectorAll('.tabbtn').forEach(x=>x.classList.remove('active'));
  document.querySelectorAll('.pane').forEach(p=>p.hidden=true);
  b.classList.add('active');
  document.getElementById(b.dataset.tab).hidden=false;
}});
</script>
</body></html>"""


def main():
    OUT.write_text(render(load_rows()), encoding="utf-8")
    print(f"{OUT} ({OUT.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
