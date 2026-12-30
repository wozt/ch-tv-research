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
#include "oc.h"
static bool tv_settings_load(Launcher *s);
static bool tv_settings_save(const Launcher *s);
static const char *launcher_open(Launcher *s, int index);
static void oc_temp_color(int t, SDL_Color *c) {
    SDL_Color lo,hi;float k;
    if(t<50){*c=(SDL_Color){140,200,255,255};return;}
    if(t<70){lo=(SDL_Color){140,200,255,255};hi=(SDL_Color){90,220,110,255};k=(t-50)/20.f;}
    else if(t<85){lo=(SDL_Color){90,220,110,255};hi=(SDL_Color){255,170,60,255};k=(t-70)/15.f;}
    else if(t<105){lo=(SDL_Color){255,170,60,255};hi=(SDL_Color){255,70,60,255};k=(t-85)/20.f;}
    else{*c=(SDL_Color){255,60,50,255};return;}
    c->r=(Uint8)(lo.r+(hi.r-lo.r)*k);c->g=(Uint8)(lo.g+(hi.g-lo.g)*k);c->b=(Uint8)(lo.b+(hi.b-lo.b)*k);c->a=255;
}
""")
ui = ui.replace('s->popup==8?(SDL_Rect){240,200,1440,680}',
                '(s->popup==8||s->popup==9)?(SDL_Rect){240,200,1440,680}')
ui = ui.replace('s->popup==7?tv_tr("Keyboard mode"):tv_tr("APPLICATION INFO")',
                's->popup==7?tv_tr("Keyboard mode"):s->popup==9?tv_tr("Menu color"):s->popup==10?tv_tr("CYBER BACKGROUND"):s->popup==11?tv_tr("SCREEN EFFECTS"):s->popup==12?tv_tr("DISPLAY"):s->popup==13?tv_tr("OVERCLOCK"):tv_tr("APPLICATION INFO")')
ui = ui.replace(''' }else if(s->page==1){
  pso_choice(p,(SDL_Rect){100,206,1720,90},tv_tr("Language"),tv_language_names,TV_LANG_COUNT,&s->language);
  if(pso_button(p,(SDL_Rect){100,320,1720,90},tv_tr("Video effects")))s->popup=1;
  pso_choice(p,(SDL_Rect){100,434,1720,90},tv_tr("Menu color"),translated_themes,15,&s->theme);
  if(pso_button(p,(SDL_Rect){100,548,1720,90},tv_tr("Opacity")))s->popup=8;
  pso_separator(p,(SDL_Rect){100,660,1720,8});
  if(pso_button(p,(SDL_Rect){100,688,1720,90},tv_tr("Save settings")))s->status=!s->test_mode&&tv_settings_save(s)?"Settings saved":"Settings not saved";
  if(pso_button(p,(SDL_Rect){100,792,1720,90},tv_tr("Load settings")))s->status=!s->test_mode&&tv_settings_load(s)?"Settings loaded":"No valid saved settings";
  if(pso_button(p,(SDL_Rect){100,898,840,52},tv_tr("Application pages")))s->popup=6;
  if(pso_button(p,(SDL_Rect){980,898,840,52},tv_tr("Keyboard mode")))s->popup=7;
 }''',
''' }else if(s->page==1){
  static PsoScrollView settings_scroll;static int settings_scroll_ready=0;
  if(!settings_scroll_ready){pso_scroll_view_init(&settings_scroll);settings_scroll.follow_focus=1;settings_scroll_ready=1;}
  SDL_Rect settings_content;
  if(pso_scroll_view_begin(p,&settings_scroll,(SDL_Rect){100,180,1720,770},940,&settings_content)){
  int cy=settings_content.y,cx=settings_content.x;
  pso_choice(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Language"),tv_language_names,TV_LANG_COUNT,&s->language);cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Cyber background")))s->popup=10;cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Screen effects")))s->popup=11;cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Display")))s->popup=12;cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Overclock")))s->popup=13;cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Menu color")))s->popup=9;cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Opacity")))s->popup=8;cy+=80;
  pso_separator(p,(SDL_Rect){cx,cy+10,1720,8});cy+=46;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Save settings")))s->status=!s->test_mode&&tv_settings_save(s)?"Settings saved":"Settings not saved";cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Load settings")))s->status=!s->test_mode&&tv_settings_load(s)?"Settings loaded":"No valid saved settings";cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,840,58},tv_tr("Application pages")))s->popup=6;
  if(pso_button(p,(SDL_Rect){cx+880,cy,840,58},tv_tr("Keyboard mode")))s->popup=7;cy+=84;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Back")))next=0;cy+=80;
  pso_scroll_view_end(p,&settings_scroll);
  }
 }''')
ui = ui.replace('''   pso_toggle(p,(SDL_Rect){530,290,860,58},tv_tr("Cyber Background"),&s->cyber_on);
   pso_widget_enabled(p,s->alpha_available&&s->cyber_on);
   pso_slider(p,(SDL_Rect){530,350,860,44},tv_tr("Cyber opacity"),&s->cyber_alpha,0,100);
   pso_widget_enabled(p,true);
   pso_toggle(p,(SDL_Rect){530,400,860,58},tv_tr("Cyber grid"),&s->grid);
   pso_toggle(p,(SDL_Rect){530,470,860,58},tv_tr("Cyber glyphs"),&s->glyphs);
   pso_choice(p,(SDL_Rect){530,540,860,58},tv_tr("FPS limit"),rates,3,&s->rate);
   pso_toggle(p,(SDL_Rect){530,610,860,58},tv_tr("CRT / Sweet Spot FX"),&s->crt);''',
'''   if(pso_button(p,(SDL_Rect){530,730,860,64},tv_tr("Back"))||pso_back(p))close=true;''')
ui = ui.replace('''  }else if(s->popup==2){''',
'''  }else if(s->popup==9){
   static const SDL_Color accents[15]={{113,239,243,255},{100,180,255,255},{91,239,174,255},{255,194,88,255},{215,130,255,255},{214,224,230,255},{210,220,230,255},{255,219,113,255},{255,116,132,255},{112,151,255,255},{232,151,96,255},{137,235,255,255},{111,224,144,255},{77,255,126,255},{122,255,224,255}};
   for(int i=0;i<15;i++){
    int cx=290+(i%3)*430,cy=290+(i/3)*72;
    PsoTheme current,tc;pso_get_theme(p,&current);tc=current;tc.text=accents[i];
    char label[160];if(s->theme==i)snprintf(label,sizeof label,"> %s",translated_themes[i]);else snprintf(label,sizeof label,"%s",translated_themes[i]);
    pso_theme(p,tc);
    if(pso_button(p,(SDL_Rect){cx,cy,400,58},label))s->theme=i;
    pso_theme(p,current);
    pso_bar(p,(SDL_Rect){cx+352,cy+9,40,40},1.f,accents[i]);
   }
   if(pso_button(p,(SDL_Rect){290,720,1320,60},tv_tr("Back"))||pso_back(p))close=true;
  }else if(s->popup==10){
   pso_toggle(p,(SDL_Rect){530,300,860,64},tv_tr("Cyber Background"),&s->cyber_on);
   pso_toggle(p,(SDL_Rect){530,390,860,64},tv_tr("Cyber grid"),&s->grid);
   pso_toggle(p,(SDL_Rect){530,480,860,64},tv_tr("Cyber glyphs"),&s->glyphs);
   if(pso_button(p,(SDL_Rect){530,730,860,64},tv_tr("Back"))||pso_back(p))close=true;
  }else if(s->popup==11){
   static PsoScrollView fx_scroll;static int fx_scroll_ready=0;
   if(!fx_scroll_ready){pso_scroll_view_init(&fx_scroll);fx_scroll.follow_focus=1;fx_scroll_ready=1;}
   SDL_Rect fx_content;
   if(pso_scroll_view_begin(p,&fx_scroll,(SDL_Rect){530,247,860,610},740,&fx_content)){
   int fy=fx_content.y,fx=fx_content.x;
   pso_toggle(p,(SDL_Rect){fx+20,fy+0,800,58},tv_tr("Barrel curve"),&s->barrel);
   pso_toggle(p,(SDL_Rect){fx+20,fy+74,800,58},tv_tr("CRT / Sweet Spot FX"),&s->crt);
   pso_toggle(p,(SDL_Rect){fx+20,fy+148,800,58},tv_tr("Bloom"),&s->bloom_on);
   pso_widget_enabled(p,s->bloom_on);
   pso_slider(p,(SDL_Rect){fx+20,fy+222,800,44},tv_tr("Bloom level"),&s->bloom,0,100);
   pso_widget_enabled(p,true);
   pso_toggle(p,(SDL_Rect){fx+20,fy+296,800,58},tv_tr("Scanlines"),&s->scan_on);
   pso_widget_enabled(p,s->scan_on);
   pso_slider(p,(SDL_Rect){fx+20,fy+370,800,44},tv_tr("Scanline level"),&s->scan_amt,0,100);
   pso_widget_enabled(p,true);
   pso_toggle(p,(SDL_Rect){fx+20,fy+444,800,58},tv_tr("Gamma"),&s->gamma_on);
   pso_widget_enabled(p,s->gamma_on);
   pso_slider(p,(SDL_Rect){fx+20,fy+518,800,44},tv_tr("Gamma level"),&s->gamma,50,200);
   pso_widget_enabled(p,true);
   pso_slider(p,(SDL_Rect){fx+20,fy+592,800,44},tv_tr("Card lines"),&s->lines,0,10);
   if(pso_button(p,(SDL_Rect){fx+20,fy+666,800,58},tv_tr("Back"))||pso_back(p))close=true;
   pso_scroll_view_end(p,&fx_scroll);
   }
  }else if(s->popup==12){
   static const char *const qualities[]={"1080p","720p"};static const char *const paths[]={"Fast","Windowed"};
   pso_choice(p,(SDL_Rect){530,290,860,64},tv_tr("Render resolution"),qualities,2,&s->render_fast);
   pso_choice(p,(SDL_Rect){530,370,860,64},tv_tr("Display path"),paths,2,&s->display_path);
   pso_choice(p,(SDL_Rect){530,450,860,64},tv_tr("FPS limit"),rates,3,&s->rate);
   pso_toggle(p,(SDL_Rect){530,530,860,64},tv_tr("FPS counter"),&s->fps_counter);
   pso_slider(p,(SDL_Rect){530,610,860,56},tv_tr("Panel gaps"),&s->panel_gap,0,200);
   if(pso_button(p,(SDL_Rect){530,730,860,64},tv_tr("Back"))||pso_back(p))close=true;
  }else if(s->popup==13){
   static PsoScrollView oc_scroll;static int oc_scroll_ready=0;
   if(!oc_scroll_ready){pso_scroll_view_init(&oc_scroll);oc_scroll.follow_focus=1;oc_scroll_ready=1;}
   static int oc_gpu=600,oc_cpu=1100,oc_cpu_min=1100,oc_gstep=2,oc_ready=0;
   static bool oc_inmenu=1,oc_launch=0;
   if(!oc_ready){oc_ready=1;oc_launch=oc_hold_get()?true:false;oc_inmenu=!oc_launch;
    const OcStats*st=oc_probe();
    if(st){if(st->gpu>0){oc_gpu=st->gpu<600?600:st->gpu>840?840:(st->gpu/12)*12;}
     for(int i=0;i<4;i++)if(st->cpu[i]>0){oc_cpu=st->cpu[i];break;}
     oc_cpu_min=oc_stock_cpu();}
    int sg,sc;if(oc_saved(&sg,&sc)){
     oc_gpu=sg<600?600:sg>840?840:(sg/12)*12;
     oc_cpu=sc<oc_cpu_min?oc_cpu_min:sc>1300?1300:sc;
     oc_state_save(oc_gpu,oc_cpu);oc_gpu_set(oc_gpu);oc_cpu_set(oc_cpu);}}
   const OcStats*oc=oc_probe();
   char kv[48];SDL_Rect oc_content;
   if(pso_scroll_view_begin(p,&oc_scroll,(SDL_Rect){530,252,860,605},780,&oc_content)){
   int oy=oc_content.y,ox=oc_content.x;
   if(oc&&oc->gpu>0)snprintf(kv,sizeof kv,"%d MHz",oc->gpu);else snprintf(kv,sizeof kv,"--");
   pso_key_value(p,(SDL_Rect){ox+20,oy+0,800,48},tv_tr("GPU clock (live)"),kv);
   if(pso_stepper(p,(SDL_Rect){ox+20,oy+74,800,56},tv_tr("GPU clock"),&oc_gpu,600,840,oc_gstep*12)){oc_state_save(oc_gpu,oc_cpu);oc_gpu_set(oc_gpu);}
   pso_slider(p,(SDL_Rect){ox+20,oy+148,800,52},tv_tr("GPU step (x12 MHz)"),&oc_gstep,1,10);
   if(oc&&oc->cpu[0]>0)snprintf(kv,sizeof kv,"%d MHz",oc->cpu[0]);else snprintf(kv,sizeof kv,"--");
   pso_key_value(p,(SDL_Rect){ox+20,oy+230,800,48},tv_tr("CPU clock (live)"),kv);
   if(pso_stepper(p,(SDL_Rect){ox+20,oy+304,800,56},tv_tr("CPU clock"),&oc_cpu,oc_cpu_min,1300,100)){oc_state_save(oc_gpu,oc_cpu);oc_cpu_set(oc_cpu);}
   pso_text(p,ox+20,oy+390,tv_tr("Core temps"));
   if(oc){PsoTheme cur,tc;pso_get_theme(p,&cur);
    for(int i=0;i<4;i++){char tb[24];snprintf(tb,sizeof tb,"C%d %d°",i,oc->temp[i]);
     oc_temp_color(oc->temp[i]<0?0:oc->temp[i],&tc.text);pso_theme(p,tc);
     pso_text(p,ox+230+i*140,oy+390,tb);}
    pso_theme(p,cur);}
   if(pso_checkbox(p,(SDL_Rect){ox+20,oy+440,800,52},tv_tr("OC menu only"),&oc_inmenu)){oc_launch=!oc_inmenu;oc_hold_set(oc_launch?1:0);}
   /* Disabled: persistent-OC modes crashed the panel on warm reboot.
      Keep the backend (oc_hold/oc_boot/ocd boot phase) for later. */
   //if(pso_checkbox(p,(SDL_Rect){ox+20,oy+500,800,52},tv_tr("Keep OC"),&oc_launch)){oc_inmenu=!oc_launch;oc_hold_set(oc_launch?1:0);}
   //if(pso_checkbox(p,(SDL_Rect){ox+20,oy+560,800,52},tv_tr("OC on boot"),&oc_reboot))oc_boot_set(oc_reboot?1:0);
   if(pso_button(p,(SDL_Rect){ox+20,oy+630,390,56},tv_tr("Save overclock")))oc_save(oc_gpu,oc_cpu);
   if(pso_button(p,(SDL_Rect){ox+430,oy+630,390,56},tv_tr("Reset clocks"))){oc_reset();oc_inmenu=1;oc_launch=0;oc_ready=0;oc_probe();}
   if(pso_button(p,(SDL_Rect){ox+20,oy+700,800,56},tv_tr("Back"))||pso_back(p))close=true;
   pso_scroll_view_end(p,&oc_scroll);
   }
  }else if(s->popup==2){''')
ui = ui.replace('''  }else if(s->popup==8){
   pso_slider(p,(SDL_Rect){290,280,1320,74},tv_tr("Base opacity"),&s->opacity,0,100);
   pso_slider(p,(SDL_Rect){290,372,1320,74},tv_tr("Opacity increase"),&s->opacity_ratio,20,50);
   char increment[64];snprintf(increment,sizeof increment,"+%d.%02d",s->opacity*s->opacity_ratio/100,s->opacity*s->opacity_ratio%100);
   pso_key_value(p,(SDL_Rect){290,460,1320,54},tv_tr("Increase per level"),increment);
   for(int i=0;i<5;i++){
    int x=290+i*266,value=pso_opacity_level(s->opacity,s->opacity_ratio,(unsigned)i);char label[64];snprintf(label,sizeof label,"LVL %d : %d%%",i,value);
    PsoTheme current;pso_get_theme(p,&current);pso_theme(p,pso_theme_opacity(base,value));
    pso_panel(p,(SDL_Rect){x,535,246,112},NULL);pso_text_aligned(p,(SDL_Rect){x,560,246,60},label,PSO_TEXT_CENTER);pso_theme(p,current);
   }
   if(pso_button(p,(SDL_Rect){290,675,620,64},tv_tr("Reset opacity levels")))s->opacity_ratio=20;
   if(pso_button(p,(SDL_Rect){950,675,670,64},tv_tr("Save settings")))s->status=!s->test_mode&&tv_settings_save(s)?"Settings saved":"Settings not saved";
  }''',
'''  }else if(s->popup==8){
   pso_slider(p,(SDL_Rect){290,265,1320,64},tv_tr("Base opacity"),&s->opacity,0,100);
   pso_widget_enabled(p,s->alpha_available&&s->cyber_on);
   pso_slider(p,(SDL_Rect){290,345,1320,64},tv_tr("Cyber opacity"),&s->cyber_alpha,0,100);
   pso_widget_enabled(p,true);
   pso_slider(p,(SDL_Rect){290,425,1320,64},tv_tr("Opacity increase"),&s->opacity_ratio,20,50);
   char increment[64];snprintf(increment,sizeof increment,"+%d.%02d",s->opacity*s->opacity_ratio/100,s->opacity*s->opacity_ratio%100);
   pso_key_value(p,(SDL_Rect){290,505,1320,50},tv_tr("Increase per level"),increment);
   for(int i=0;i<5;i++){
    int x=290+i*266,value=pso_opacity_level(s->opacity,s->opacity_ratio,(unsigned)i);char label[64];snprintf(label,sizeof label,"LVL %d : %d%%",i,value);
    PsoTheme current;pso_get_theme(p,&current);pso_theme(p,pso_theme_opacity(base,value));
    pso_panel(p,(SDL_Rect){x,575,246,100},NULL);pso_text_aligned(p,(SDL_Rect){x,598,246,56},label,PSO_TEXT_CENTER);pso_theme(p,current);
   }
   if(pso_button(p,(SDL_Rect){290,700,620,60},tv_tr("Reset opacity levels")))s->opacity_ratio=20;
   if(pso_button(p,(SDL_Rect){950,700,670,60},tv_tr("Save settings")))s->status=!s->test_mode&&tv_settings_save(s)?"Settings saved":"Settings not saved";
  }''')
ui = ui.replace('int popup, slots[3]', 'int popup, bloom, lines, scan_amt, render_fast, panel_gap, gamma, display_path, slots[3]')
ui = ui.replace('bool effects,grid,glyphs,crt;', 'bool effects,grid,glyphs,crt,barrel,fps_counter,bloom_on,scan_on,gamma_on;')
ui = ui.replace('if(package_managed(s->context_app))package_record("launcher-info",apps[s->context_app].id,&package_draft);', '')
ui = ui.replace('pso_theme(p,pso_theme_opacity(base,pso_opacity_level(s->opacity,s->opacity_ratio,popup_depth)));',
                'pso_theme(p,pso_theme_opacity(base,pso_opacity_level(s->opacity,s->opacity_ratio,depth)));')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,760,860,64},tv_tr("Back"))||pso_back(p))close=true;',
                'if(s->popup>=2&&s->popup<=8&&(pso_button(p,(SDL_Rect){530,760,860,64},tv_tr("Back"))||pso_back(p)))close=true;')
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
