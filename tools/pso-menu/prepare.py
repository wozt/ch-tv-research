"""Extract the pinned TV launcher's UI without its desktop event/process loop."""
import json
import shutil
import sys
from pathlib import Path

from PIL import Image, ImageDraw

source, dest = map(Path, sys.argv[1:])
launcher = (source / "examples/tv-launcher/main.c").read_text()
# Keep the upstream widget tree, dialogs, footer, registry and icon loader.
# The replacement handlers live in menu.c; the SDK checkout is never edited.
begin = launcher.index("static const char *launcher_open(")
end = launcher.index("static void running_marker(")
ui = launcher[:begin] + launcher[end:launcher.index("int main(")]
start = ui.index(" if(!s->moving&&!s->popup&&(s->page==0||s->page==2))")
end = ui.index(" int selected=app_at", start)
ui = ui[:start] + """
 if(!s->popup&&(s->page==0||s->page==2))
  hints[n++]=pso_control_named(s->prompts,"info","INFO",tv_tr("Options"));
 hints[n++]=pso_control_named(s->prompts,"exit","EXIT","Close menu");
""" + ui[end:]
ui = ui.replace('#include "settings_store.h"', """
static bool tv_settings_load(Launcher *s);
static bool tv_settings_save(const Launcher *s);
static const char *launcher_open(Launcher *s, int index);
""")
ui = ui.replace('pso_toggle(p,(SDL_Rect){530,610,860,58},tv_tr("CRT / Sweet Spot FX"),&s->crt);',
                'pso_key_value(p,(SDL_Rect){530,610,860,58},"CRT","Unavailable on this display");\n'
                '   pso_slider(p,(SDL_Rect){530,680,860,44},tv_tr("Bloom"),&s->bloom,0,100);')
ui = ui.replace('int popup, slots[3]', 'int popup, bloom, slots[3]')
ui = ui.replace('if(package_managed(s->context_app))package_record("launcher-info",apps[s->context_app].id,&package_draft);', '')
(dest / "launcher.inc").write_text(ui)

assets = dest / "lib/pso-menu/current"
for name in ("assets/fonts", "assets/tv-languages", "presets", "themes", "shaders"):
    shutil.copytree(source / name, assets / name, dirs_exist_ok=True)
for name in ("assets/pso-glyph-demo-atlas.bmp", "LICENSE", "THIRD_PARTY_NOTICES.md", "REUSE.toml"):
    shutil.copyfile(source / name, assets / name)
shutil.copyfile(source / "assets/local/pso-glyph-reference-0948.bmp",
                assets / "assets/pso-glyph-reference-0948.bmp")
icons = assets / "assets/tv-apps"
icons.mkdir(exist_ok=True)
icon = Image.new("RGB", (144, 144), "#05262f")
draw = ImageDraw.Draw(icon)
draw.rounded_rectangle((4, 20, 139, 119), 12, outline="#80eaff", width=4)
for i, color in enumerate(("white", "yellow", "cyan", "lime", "magenta", "red", "blue")):
    draw.rectangle((12+17*i, 30, 28+17*i, 90), fill=color)
    draw.rectangle((12+17*i, 93, 28+17*i, 109), fill=(i*40,)*3)
draw.ellipse((40, 38, 104, 102), outline="white", width=3)
draw.line((72, 32, 72, 108), fill="white", width=2)
draw.line((32, 70, 112, 70), fill="white", width=2)
icon.save(icons / "pattern.bmp")
if dest.name == "host":
    cfg = json.loads(Path(__file__).with_name("config.json").read_text().replace("/home/chiq", str(dest)))
    cfg["apps"][0]["requires"] = ""
    (dest / "pso-menu").mkdir(exist_ok=True)
    sample = dest / "example.json"
    sample.write_text(json.dumps(cfg, indent=2))
    sample.chmod(0o600)
