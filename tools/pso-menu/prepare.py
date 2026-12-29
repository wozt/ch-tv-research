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
ui = ui.replace(':(SDL_Rect){480,200,960,680},s->popup==8?',
                ':(SDL_Rect){480,200,960,680},s->popup==8?')
ui = ui.replace('''   pso_toggle(p,(SDL_Rect){530,290,860,58},tv_tr("Cyber Background"),&s->cyber_on);
   pso_widget_enabled(p,s->alpha_available&&s->cyber_on);
   pso_slider(p,(SDL_Rect){530,350,860,44},tv_tr("Cyber opacity"),&s->cyber_alpha,0,100);
   pso_widget_enabled(p,true);
   pso_toggle(p,(SDL_Rect){530,400,860,58},tv_tr("Cyber grid"),&s->grid);
   pso_toggle(p,(SDL_Rect){530,470,860,58},tv_tr("Cyber glyphs"),&s->glyphs);
   pso_choice(p,(SDL_Rect){530,540,860,58},tv_tr("FPS limit"),rates,3,&s->rate);
   pso_toggle(p,(SDL_Rect){530,610,860,58},tv_tr("CRT / Sweet Spot FX"),&s->crt);''',
'''   static PsoScrollView fx_scroll;static int fx_scroll_ready=0;static const char *const qualities[]={"1080p","720p"};static const char *const paths[]={"Fast","Windowed"};
   if(!fx_scroll_ready){pso_scroll_view_init(&fx_scroll);fx_scroll.follow_focus=1;fx_scroll_ready=1;}
   SDL_Rect fx_content;
   if(pso_scroll_view_begin(p,&fx_scroll,(SDL_Rect){530,247,860,610},1400,&fx_content)){
   pso_toggle(p,(SDL_Rect){fx_content.x+20,fx_content.y+0,800,58},tv_tr("Cyber Background"),&s->cyber_on);
   pso_widget_enabled(p,s->alpha_available&&s->cyber_on);
   pso_slider(p,(SDL_Rect){fx_content.x+20,fx_content.y+74,800,44},tv_tr("Cyber opacity"),&s->cyber_alpha,0,100);
   pso_widget_enabled(p,true);
   pso_toggle(p,(SDL_Rect){fx_content.x+20,fx_content.y+148,800,58},tv_tr("Cyber grid"),&s->grid);
   pso_toggle(p,(SDL_Rect){fx_content.x+20,fx_content.y+222,800,58},tv_tr("Cyber glyphs"),&s->glyphs);
   pso_choice(p,(SDL_Rect){fx_content.x+20,fx_content.y+296,800,58},tv_tr("FPS limit"),rates,3,&s->rate);
   pso_toggle(p,(SDL_Rect){fx_content.x+20,fx_content.y+370,800,58},tv_tr("FPS counter"),&s->fps_counter);
   pso_toggle(p,(SDL_Rect){fx_content.x+20,fx_content.y+444,800,58},tv_tr("Barrel curve"),&s->barrel);
   pso_toggle(p,(SDL_Rect){fx_content.x+20,fx_content.y+518,800,58},tv_tr("Bloom"),&s->bloom_on);
   pso_widget_enabled(p,s->bloom_on);
   pso_slider(p,(SDL_Rect){fx_content.x+20,fx_content.y+592,800,44},tv_tr("Bloom level"),&s->bloom,0,100);
   pso_widget_enabled(p,true);
   pso_slider(p,(SDL_Rect){fx_content.x+20,fx_content.y+666,800,44},tv_tr("Card lines"),&s->lines,0,10);
   pso_toggle(p,(SDL_Rect){fx_content.x+20,fx_content.y+740,800,58},tv_tr("Scanlines"),&s->scan_on);
   pso_widget_enabled(p,s->scan_on);
   pso_slider(p,(SDL_Rect){fx_content.x+20,fx_content.y+814,800,44},tv_tr("Scanline level"),&s->scan_amt,0,100);
   pso_widget_enabled(p,true);
   pso_choice(p,(SDL_Rect){fx_content.x+20,fx_content.y+888,800,58},tv_tr("Render resolution"),qualities,2,&s->render_fast);
   pso_slider(p,(SDL_Rect){fx_content.x+20,fx_content.y+962,800,44},tv_tr("Panel gaps"),&s->panel_gap,0,200);
   pso_toggle(p,(SDL_Rect){fx_content.x+20,fx_content.y+1036,800,58},tv_tr("Gamma"),&s->gamma_on);
   pso_widget_enabled(p,s->gamma_on);
   pso_slider(p,(SDL_Rect){fx_content.x+20,fx_content.y+1110,800,44},tv_tr("Gamma level"),&s->gamma,50,200);
   pso_widget_enabled(p,true);
   pso_choice(p,(SDL_Rect){fx_content.x+20,fx_content.y+1184,800,58},tv_tr("Display path"),paths,2,&s->display_path);
   pso_slider(p,(SDL_Rect){fx_content.x+20,fx_content.y+1258,800,44},tv_tr("Panel opacity"),&s->opacity,0,100);
   if(pso_button(p,(SDL_Rect){fx_content.x+20,fx_content.y+1332,800,58},tv_tr("Back")))close=true;
   pso_scroll_view_end(p,&fx_scroll);
   }''')
ui = ui.replace('int popup, slots[3]', 'int popup, bloom, lines, scan_amt, render_fast, panel_gap, gamma, display_path, slots[3]')
ui = ui.replace('bool effects,grid,glyphs,crt;', 'bool effects,grid,glyphs,crt,barrel,fps_counter,bloom_on,scan_on,gamma_on;')
ui = ui.replace('if(package_managed(s->context_app))package_record("launcher-info",apps[s->context_app].id,&package_draft);', '')
ui = ui.replace('pso_theme(p,pso_theme_opacity(base,pso_opacity_level(s->opacity,s->opacity_ratio,popup_depth)));',
                'pso_theme(p,pso_theme_opacity(base,pso_opacity_level(s->opacity,s->opacity_ratio,depth)));')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,760,860,64},tv_tr("Back"))||pso_back(p))close=true;',
                'if((s->popup!=1&&pso_button(p,(SDL_Rect){530,760,860,64},tv_tr("Back")))||pso_back(p))close=true;')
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
