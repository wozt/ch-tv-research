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
bool pso_slider5(Pso *p,SDL_Rect r,const char *s,int *v,int lo,int hi);
void pso_desc_reset(void);
void pso_desc_add(SDL_Rect r,const char *d);
const char *pso_desc_lookup(Pso *p);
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
ui = ui.replace('int next=s->page; bool modal=s->popup!=0; pso_begin(p,t);',
                'int next=s->page; bool modal=s->popup!=0; pso_desc_reset();pso_begin(p,t);')
# Footer: resolve focused/hovered widget description first, keep legacy
# fallbacks; draw it AFTER the modal block so popups cannot dim it.
ui = ui.replace('const char *desc=s->page==0?',
                'const char *desc=pso_desc_lookup(p);if(!desc)desc=s->page==0?')
ui = ui.replace(''' footer(p,s,t);
 if(modal){''',''' if(modal){''')
ui = ui.replace(''' }else if(s->page!=0&&s->page!=3&&pso_back(p))next=0;
 pso_theme(p,base);pso_end(p);''',''' }else if(s->page!=0&&s->page!=3&&pso_back(p))next=0;
 footer(p,s,t);
 pso_theme(p,base);pso_end(p);''')
ui = ui.replace('s->popup==8?(SDL_Rect){240,200,1440,680}',
                '(s->popup==8||s->popup==9)?(SDL_Rect){240,200,1440,680}')
ui = ui.replace('s->popup==7?tv_tr("Keyboard mode"):tv_tr("APPLICATION INFO")',
                's->popup==7?tv_tr("Keyboard mode"):s->popup==9?tv_tr("Menu color"):s->popup==10?tv_tr("CYBER BACKGROUND"):s->popup==11?tv_tr("SCREEN EFFECTS"):s->popup==12?tv_tr("DISPLAY"):s->popup==13?tv_tr("OVERCLOCK"):s->popup==14?tv_tr("RETRO FX"):s->popup==15?tv_tr("FONT"):tv_tr("APPLICATION INFO")')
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
  pso_choice(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Language"),tv_language_names,TV_LANG_COUNT,&s->language);pso_desc_add((SDL_Rect){cx,cy,1720,64},"Choose the menu language.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Cyber background")))s->popup=10;pso_desc_add((SDL_Rect){cx,cy,1720,64},"Animated matrix-style background behind the menu.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Screen effects")))s->popup=11;pso_desc_add((SDL_Rect){cx,cy,1720,64},"CRT curve, scanlines, bloom and color grading.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Display")))s->popup=12;pso_desc_add((SDL_Rect){cx,cy,1720,64},"Render resolution, display path and FPS counter.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Overclock")))s->popup=13;pso_desc_add((SDL_Rect){cx,cy,1720,64},"GPU and CPU clock settings.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Retro FX")))s->popup=14;pso_desc_add((SDL_Rect){cx,cy,1720,64},"VHS-style retro screen effects.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Font")))s->popup=15;pso_desc_add((SDL_Rect){cx,cy,1720,64},"Menu font family.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Menu color")))s->popup=9;pso_desc_add((SDL_Rect){cx,cy,1720,64},"Accent color theme.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Opacity")))s->popup=8;pso_desc_add((SDL_Rect){cx,cy,1720,64},"Menu panel transparency levels.");cy+=80;
  pso_separator(p,(SDL_Rect){cx,cy+10,1720,8});cy+=46;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Save settings")))s->status=!s->test_mode&&tv_settings_save(s)?"Settings saved":"Settings not saved";pso_desc_add((SDL_Rect){cx,cy,1720,64},"Write current settings to session.json.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Load settings")))s->status=!s->test_mode&&tv_settings_load(s)?"Settings loaded":"No valid saved settings";pso_desc_add((SDL_Rect){cx,cy,1720,64},"Restore the saved settings.");cy+=80;
  if(pso_button(p,(SDL_Rect){cx,cy,840,58},tv_tr("Application pages")))s->popup=6;pso_desc_add((SDL_Rect){cx,cy,840,58},"Add or remove app grid pages.");
  if(pso_button(p,(SDL_Rect){cx+880,cy,840,58},tv_tr("Keyboard mode")))s->popup=7;pso_desc_add((SDL_Rect){cx+880,cy,840,58},"Keyboard input behavior.");cy+=84;
  if(pso_button(p,(SDL_Rect){cx,cy,1720,64},tv_tr("Back")))next=0;pso_desc_add((SDL_Rect){cx,cy,1720,64},"Return to the app grid.");cy+=80;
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
    pso_desc_add((SDL_Rect){cx,cy,400,58},"Apply this accent color theme.");
    pso_theme(p,current);
    pso_bar(p,(SDL_Rect){cx+352,cy+9,40,40},1.f,accents[i]);
   }
   if(pso_button(p,(SDL_Rect){290,720,1320,60},tv_tr("Back"))||pso_back(p))close=true;
   pso_desc_add((SDL_Rect){290,720,1320,60},"Return to the previous page.");
  }else if(s->popup==10){
   pso_toggle(p,(SDL_Rect){530,300,860,64},tv_tr("Cyber Background"),&s->cyber_on);pso_desc_add((SDL_Rect){530,300,860,64},"Show the animated cyber background.");
   pso_toggle(p,(SDL_Rect){530,390,860,64},tv_tr("Cyber grid"),&s->grid);pso_desc_add((SDL_Rect){530,390,860,64},"Perspective grid overlay on the cyber background.");
   pso_toggle(p,(SDL_Rect){530,480,860,64},tv_tr("Cyber glyphs"),&s->glyphs);pso_desc_add((SDL_Rect){530,480,860,64},"Floating glyph characters on the cyber background.");
   if(pso_button(p,(SDL_Rect){530,730,860,64},tv_tr("Back"))||pso_back(p))close=true;
   pso_desc_add((SDL_Rect){530,730,860,64},"Return to the previous page.");
  }else if(s->popup==11){
   static PsoScrollView fx_scroll;static int fx_scroll_ready=0;
   if(!fx_scroll_ready){pso_scroll_view_init(&fx_scroll);fx_scroll.follow_focus=1;fx_scroll_ready=1;}
   SDL_Rect fx_content;
   if(pso_scroll_view_begin(p,&fx_scroll,(SDL_Rect){530,247,860,610},740,&fx_content)){
   int fy=fx_content.y,fx=fx_content.x;
   pso_toggle(p,(SDL_Rect){fx+20,fy+0,800,58},tv_tr("Barrel curve"),&s->barrel);pso_desc_add((SDL_Rect){fx+20,fy+0,800,58},"CRT barrel distortion warp.");
   pso_toggle(p,(SDL_Rect){fx+20,fy+74,800,58},tv_tr("CRT / Sweet Spot FX"),&s->crt);pso_desc_add((SDL_Rect){fx+20,fy+74,800,58},"Full CRT shader pack: curve, vignette, scan and color fringe.");
   pso_toggle(p,(SDL_Rect){fx+20,fy+148,800,58},tv_tr("Bloom"),&s->bloom_on);pso_desc_add((SDL_Rect){fx+20,fy+148,800,58},"Soft glow around bright areas.");
   pso_widget_enabled(p,s->bloom_on);
   pso_slider(p,(SDL_Rect){fx+20,fy+222,800,44},tv_tr("Bloom level"),&s->bloom,0,100);pso_desc_add((SDL_Rect){fx+20,fy+222,800,44},"Bloom intensity, 0 to 100.");
   pso_widget_enabled(p,true);
   pso_toggle(p,(SDL_Rect){fx+20,fy+296,800,58},tv_tr("Scanlines"),&s->scan_on);pso_desc_add((SDL_Rect){fx+20,fy+296,800,58},"Horizontal scanline mask.");
   pso_widget_enabled(p,s->scan_on);
   pso_slider(p,(SDL_Rect){fx+20,fy+370,800,44},tv_tr("Scanline level"),&s->scan_amt,0,100);pso_desc_add((SDL_Rect){fx+20,fy+370,800,44},"Scanline darkness, 0 to 100.");
   pso_widget_enabled(p,true);
   pso_toggle(p,(SDL_Rect){fx+20,fy+444,800,58},tv_tr("Gamma"),&s->gamma_on);pso_desc_add((SDL_Rect){fx+20,fy+444,800,58},"Gamma correction curve.");
   pso_widget_enabled(p,s->gamma_on);
   pso_slider(p,(SDL_Rect){fx+20,fy+518,800,44},tv_tr("Gamma level"),&s->gamma,50,200);pso_desc_add((SDL_Rect){fx+20,fy+518,800,44},"Gamma value in percent, 50 to 200.");
   pso_widget_enabled(p,true);
   pso_slider(p,(SDL_Rect){fx+20,fy+592,800,44},tv_tr("Card lines"),&s->lines,0,10);pso_desc_add((SDL_Rect){fx+20,fy+592,800,44},"Horizontal divider lines on app cards.");
   if(pso_button(p,(SDL_Rect){fx+20,fy+666,800,58},tv_tr("Back"))||pso_back(p))close=true;
   pso_desc_add((SDL_Rect){fx+20,fy+666,800,58},"Return to the previous page.");
   pso_scroll_view_end(p,&fx_scroll);
   }
  }else if(s->popup==12){
   static const char *const qualities[]={"1080p","900p","720p"};static const char *const paths[]={"Fast","Windowed"};
   pso_choice(p,(SDL_Rect){530,290,860,64},tv_tr("Render resolution"),qualities,3,&s->render_fast);pso_desc_add((SDL_Rect){530,290,860,64},"Internal render resolution before upscale: 1080p native, 900p or 720p fast path.");
   pso_choice(p,(SDL_Rect){530,370,860,64},tv_tr("Display path"),paths,2,&s->display_path);pso_desc_add((SDL_Rect){530,370,860,64},"Direct framebuffer output or windowed path.");
   pso_choice(p,(SDL_Rect){530,450,860,64},tv_tr("FPS limit"),rates,3,&s->rate);pso_desc_add((SDL_Rect){530,450,860,64},"Cap the menu frame rate.");
   pso_toggle(p,(SDL_Rect){530,530,860,64},tv_tr("FPS counter"),&s->fps_counter);pso_desc_add((SDL_Rect){530,530,860,64},"Show the FPS and frame time overlay.");
   pso_slider(p,(SDL_Rect){530,610,860,56},tv_tr("Panel gaps"),&s->panel_gap,0,200);pso_desc_add((SDL_Rect){530,610,860,56},"Spacing between UI panels, 0 to 200.");
   if(pso_button(p,(SDL_Rect){530,730,860,64},tv_tr("Back"))||pso_back(p))close=true;
   pso_desc_add((SDL_Rect){530,730,860,64},"Return to the previous page.");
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
   if(pso_stepper(p,(SDL_Rect){ox+20,oy+74,800,56},tv_tr("GPU clock"),&oc_gpu,600,840,oc_gstep*12)){oc_state_save(oc_gpu,oc_cpu);oc_save(oc_gpu,oc_cpu);oc_gpu_set(oc_gpu);}
   pso_desc_add((SDL_Rect){ox+20,oy+74,800,56},"Set the GPU clock in MHz.");
   pso_slider(p,(SDL_Rect){ox+20,oy+148,800,52},tv_tr("GPU step (x12 MHz)"),&oc_gstep,1,10);pso_desc_add((SDL_Rect){ox+20,oy+148,800,52},"GPU stepper increment, x12 MHz.");
   if(oc&&oc->cpu[0]>0)snprintf(kv,sizeof kv,"%d MHz",oc->cpu[0]);else snprintf(kv,sizeof kv,"--");
   pso_key_value(p,(SDL_Rect){ox+20,oy+230,800,48},tv_tr("CPU clock (live)"),kv);
   if(pso_stepper(p,(SDL_Rect){ox+20,oy+304,800,56},tv_tr("CPU clock"),&oc_cpu,oc_cpu_min,1300,100)){oc_state_save(oc_gpu,oc_cpu);oc_save(oc_gpu,oc_cpu);oc_cpu_set(oc_cpu);}
   pso_desc_add((SDL_Rect){ox+20,oy+304,800,56},"Set the CPU cluster clock in MHz.");
   pso_text(p,ox+20,oy+390,tv_tr("Core temps"));
   if(oc){PsoTheme cur,tc;pso_get_theme(p,&cur);
    for(int i=0;i<4;i++){char tb[24];snprintf(tb,sizeof tb,"C%d %d°",i,oc->temp[i]);
     oc_temp_color(oc->temp[i]<0?0:oc->temp[i],&tc.text);pso_theme(p,tc);
     pso_text(p,ox+230+i*140,oy+390,tb);}
    pso_theme(p,cur);}
   if(pso_checkbox(p,(SDL_Rect){ox+20,oy+440,800,52},tv_tr("OC menu only"),&oc_inmenu)){oc_launch=!oc_inmenu;oc_hold_set(oc_launch?1:0);}
   pso_desc_add((SDL_Rect){ox+20,oy+440,800,52},"Apply the overclock only while this menu runs.");
   /* Disabled: persistent-OC modes crashed the panel on warm reboot.
      Keep the backend (oc_hold/oc_boot/ocd boot phase) for later. */
   //if(pso_checkbox(p,(SDL_Rect){ox+20,oy+500,800,52},tv_tr("Keep OC"),&oc_launch)){oc_inmenu=!oc_launch;oc_hold_set(oc_launch?1:0);}
   //if(pso_checkbox(p,(SDL_Rect){ox+20,oy+560,800,52},tv_tr("OC on boot"),&oc_reboot))oc_boot_set(oc_reboot?1:0);
   if(pso_button(p,(SDL_Rect){ox+20,oy+630,390,56},tv_tr("Save overclock")))oc_save(oc_gpu,oc_cpu);
   pso_desc_add((SDL_Rect){ox+20,oy+630,390,56},"Persist the clocks to pso_oc_saved.");
   if(pso_button(p,(SDL_Rect){ox+430,oy+630,390,56},tv_tr("Reset clocks"))){oc_reset();oc_inmenu=1;oc_launch=0;oc_ready=0;oc_probe();}
   pso_desc_add((SDL_Rect){ox+430,oy+630,390,56},"Restore the stock clocks.");
   if(pso_button(p,(SDL_Rect){ox+20,oy+700,800,56},tv_tr("Back"))||pso_back(p))close=true;
   pso_desc_add((SDL_Rect){ox+20,oy+700,800,56},"Return to the previous page.");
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
   pso_slider(p,(SDL_Rect){290,265,1320,64},tv_tr("Base opacity"),&s->opacity,0,100);pso_desc_add((SDL_Rect){290,265,1320,64},"Base menu panel opacity, 0 to 100.");
   pso_widget_enabled(p,s->alpha_available&&s->cyber_on);
   pso_slider(p,(SDL_Rect){290,345,1320,64},tv_tr("Cyber opacity"),&s->cyber_alpha,0,100);pso_desc_add((SDL_Rect){290,345,1320,64},"Cyber background layer opacity, 0 to 100.");
   pso_widget_enabled(p,true);
   pso_slider(p,(SDL_Rect){290,425,1320,64},tv_tr("Opacity increase"),&s->opacity_ratio,20,50);pso_desc_add((SDL_Rect){290,425,1320,64},"Opacity added per depth level, 20 to 50 percent.");
   char increment[64];snprintf(increment,sizeof increment,"+%d.%02d",s->opacity*s->opacity_ratio/100,s->opacity*s->opacity_ratio%100);
   pso_key_value(p,(SDL_Rect){290,505,1320,50},tv_tr("Increase per level"),increment);
   for(int i=0;i<5;i++){
    int x=290+i*266,value=pso_opacity_level(s->opacity,s->opacity_ratio,(unsigned)i);char label[64];snprintf(label,sizeof label,"LVL %d : %d%%",i,value);
    PsoTheme current;pso_get_theme(p,&current);pso_theme(p,pso_theme_opacity(base,value));
    pso_panel(p,(SDL_Rect){x,575,246,100},NULL);pso_text_aligned(p,(SDL_Rect){x,598,246,56},label,PSO_TEXT_CENTER);pso_theme(p,current);
   }
   if(pso_button(p,(SDL_Rect){290,700,620,60},tv_tr("Reset opacity levels")))s->opacity_ratio=20;
   pso_desc_add((SDL_Rect){290,700,620,60},"Restore the default opacity curve.");
   if(pso_button(p,(SDL_Rect){950,700,670,60},tv_tr("Save settings")))s->status=!s->test_mode&&tv_settings_save(s)?"Settings saved":"Settings not saved";
   pso_desc_add((SDL_Rect){950,700,670,60},"Write current settings to session.json.");
  }''')
ui = ui.replace('''  }else if(s->popup==2){''',
'''  }else if(s->popup==14){
   static PsoScrollView retro_scroll;static int retro_scroll_ready=0;
   if(!retro_scroll_ready){pso_scroll_view_init(&retro_scroll);retro_scroll.follow_focus=1;retro_scroll_ready=1;}
   static const char *const rnames[7]={"Ambient light","Flicker","Glow line","Signal dropout","Sync jitter","Random jitter","Ghost image"};
   static const char *const rlevels[7]={"Ambient","Flicker","Glow","Dropout","Sync","Jitter","Ghost"};
   SDL_Rect retro_content;
   if(pso_scroll_view_begin(p,&retro_scroll,(SDL_Rect){530,247,860,610},1900,&retro_content)){
   int ry=retro_content.y,rx=retro_content.x;
   for(int i=0;i<7;i++){
    int ah=116;
    pso_toggle(p,(SDL_Rect){rx+20,ry,800,54},rnames[i],&s->retro_on[i]);
    pso_desc_add((SDL_Rect){rx+20,ry,800,54},"Enable this retro effect.");
    pso_widget_enabled(p,s->retro_on[i]);
    pso_slider(p,(SDL_Rect){rx+20,ry+60,800,42},rlevels[i],&s->retro_lvl[i],0,100);
    pso_desc_add((SDL_Rect){rx+20,ry+60,800,42},"Effect intensity, 0 to 100.");
    if(i==4){pso_slider(p,(SDL_Rect){rx+20,ry+104,800,42},tv_tr("Sync hold (ms)"),&s->retro_hold[4],50,2000);pso_desc_add((SDL_Rect){rx+20,ry+104,800,42},"How long each sync jitter pattern stays, in ms.");ah=174;}
    if(i==2){
     static const char *const gm[3]={"Top to bottom","Bottom to top","Ping-pong"};
     pso_choice(p,(SDL_Rect){rx+20,ry+108,800,64},tv_tr("Glow mode"),gm,3,&s->retro_glow_mode);
     pso_desc_add((SDL_Rect){rx+20,ry+108,800,64},"Direction of the glow band travel.");
     pso_slider(p,(SDL_Rect){rx+20,ry+180,800,42},tv_tr("Glow speed"),&s->retro_glow_sp,0,100);pso_desc_add((SDL_Rect){rx+20,ry+180,800,42},"Glow band speed, 0 to 100.");
     pso_slider(p,(SDL_Rect){rx+20,ry+232,800,42},tv_tr("Glow width"),&s->retro_glow_w,0,100);pso_desc_add((SDL_Rect){rx+20,ry+232,800,42},"Glow band thickness, 0 to 100.");
     ah=284;
    }
    if(i==3){
     pso_slider(p,(SDL_Rect){rx+20,ry+108,800,42},tv_tr("Dropout rate"),&s->retro_do_rate,0,100);pso_desc_add((SDL_Rect){rx+20,ry+108,800,42},"How often the dropout pattern changes, 0 to 100.");
     pso_slider(p,(SDL_Rect){rx+20,ry+162,800,42},tv_tr("Dropout density"),&s->retro_do_den,0,100);pso_desc_add((SDL_Rect){rx+20,ry+162,800,42},"Share of screen rows affected, 0 to 100.");
     pso_slider(p,(SDL_Rect){rx+20,ry+216,800,42},tv_tr("Max shadowing"),&s->retro_do_dep,0,100);pso_desc_add((SDL_Rect){rx+20,ry+216,800,42},"Deepest blackout level, 0 to 100.");
     pso_slider(p,(SDL_Rect){rx+20,ry+270,800,42},tv_tr("Dropout fade"),&s->retro_do_fade,0,100);pso_desc_add((SDL_Rect){rx+20,ry+270,800,42},"Fade in/out width of each dropout, 0 to 100.");
     ah=328;
    }
    pso_widget_enabled(p,true);
    ry+=ah;
   }
   if(pso_button(p,(SDL_Rect){rx+20,ry,800,56},tv_tr("Power cycle")))display_retro_power();
   pso_desc_add((SDL_Rect){rx+20,ry,800,56},"Trigger a screen power-off/on cycle.");
   ry+=72;
   pso_separator(p,(SDL_Rect){rx+20,ry,800,6});ry+=22;
   if(pso_button(p,(SDL_Rect){rx+20,ry,800,56},tv_tr("Back"))||pso_back(p))close=true;
   pso_desc_add((SDL_Rect){rx+20,ry,800,56},"Return to the previous page.");
   pso_scroll_view_end(p,&retro_scroll);
   }
  }else if(s->popup==15){
   static const char *const fnames[24]={"DejaVu Sans","DejaVu Sans Bold","DejaVu Serif","DejaVu Sans Mono","Liberation Sans","Liberation Serif","Liberation Mono","Hack","Lato","Quicksand","FreeSans","FreeSerif","FreeMono","Nimbus Sans","Nimbus Roman","Nimbus Mono","Cantarell","Amiga","IBM 3270","C64","Oxanium","Rajdhani","Share Tech Mono","Unifont"};
   static PsoScrollView font_scroll;static int font_scroll_ready=0;
   if(!font_scroll_ready){pso_scroll_view_init(&font_scroll);font_scroll.follow_focus=1;font_scroll_ready=1;}
   SDL_Rect font_content;
   if(pso_scroll_view_begin(p,&font_scroll,(SDL_Rect){530,247,860,610},1990,&font_content)){
   int fy=font_content.y,fx=font_content.x;
   for(int i=0;i<24;i++){
    char fl[80];snprintf(fl,sizeof fl,"%s%s",fnames[i],s->font_sel==i?"  >":"");
    if(pso_button(p,(SDL_Rect){fx+20,fy,800,62},fl))s->font_sel=i;
    pso_desc_add((SDL_Rect){fx+20,fy,800,62},"Use this font for the menu.");
    fy+=74;
   }
   pso_separator(p,(SDL_Rect){fx+20,fy+8,800,6});fy+=30;
   if(pso_button(p,(SDL_Rect){fx+20,fy,800,62},tv_tr("Back"))||pso_back(p))close=true;
   pso_desc_add((SDL_Rect){fx+20,fy,800,62},"Return to the previous page.");
   pso_scroll_view_end(p,&font_scroll);
   }
  }else if(s->popup==2){''')
ui = ui.replace('int popup, slots[3]', 'int popup, bloom, lines, scan_amt, render_fast, panel_gap, gamma, display_path, retro_lvl[7], retro_hold[7], retro_glow_mode, retro_glow_sp, retro_glow_w, retro_do_rate, retro_do_den, retro_do_dep, retro_do_fade, font_sel, slots[3]')
ui = ui.replace('bool effects,grid,glyphs,crt;', 'bool effects,grid,glyphs,crt,barrel,fps_counter,bloom_on,scan_on,gamma_on,retro_on[7];')
ui = ui.replace('if(package_managed(s->context_app))package_record("launcher-info",apps[s->context_app].id,&package_draft);', '')
ui = ui.replace('pso_theme(p,pso_theme_opacity(base,pso_opacity_level(s->opacity,s->opacity_ratio,popup_depth)));',
                'pso_theme(p,pso_theme_opacity(base,pso_opacity_level(s->opacity,s->opacity_ratio,depth)));')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,760,860,64},tv_tr("Back"))||pso_back(p))close=true;',
                'pso_desc_add((SDL_Rect){530,760,860,64},"Return to the previous page.");\n  if(s->popup>=2&&s->popup<=8&&(pso_button(p,(SDL_Rect){530,760,860,64},tv_tr("Back"))||pso_back(p)))close=true;')
# Descriptions for the remaining upstream popup controls.
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,670,420,58},tv_tr("Return to application"))){',
                'pso_desc_add((SDL_Rect){530,670,420,58},"Switch back to the running application.");\n    if(pso_button(p,(SDL_Rect){530,670,420,58},tv_tr("Return to application"))){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){970,670,420,58},tv_tr("Close application"))){',
                'pso_desc_add((SDL_Rect){970,670,420,58},"Request the application to close.");\n    if(pso_button(p,(SDL_Rect){970,670,420,58},tv_tr("Close application"))){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,270,860,64},s->context_slot<0?tv_tr("Add to favorites"):tv_tr("Remove from favorites"))){',
                'pso_desc_add((SDL_Rect){530,270,860,64},s->context_slot<0?"Assign this application to a favorites slot.":"Remove this application from favorites.");\n   if(pso_button(p,(SDL_Rect){530,270,860,64},s->context_slot<0?tv_tr("Add to favorites"):tv_tr("Remove from favorites"))){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,350,860,64},tv_tr("Information"))){',
                'pso_desc_add((SDL_Rect){530,350,860,64},"Show package details for this application.");\n   if(pso_button(p,(SDL_Rect){530,350,860,64},tv_tr("Information"))){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,430,860,64},tv_tr(package_managed(s->context_app)?"Update .psoapp":"Edit application"))){',
                'pso_desc_add((SDL_Rect){530,430,860,64},package_managed(s->context_app)?"Update the installed .psoapp package.":"Edit this application entry.");\n    if(pso_button(p,(SDL_Rect){530,430,860,64},tv_tr(package_managed(s->context_app)?"Update .psoapp":"Edit application"))){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,510,860,64},tv_tr("Move application"))){',
                'pso_desc_add((SDL_Rect){530,510,860,64},"Reorder this application on the grid.");\n    if(pso_button(p,(SDL_Rect){530,510,860,64},tv_tr("Move application"))){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,590,860,64},tv_tr(package_managed(s->context_app)?"Uninstall .psoapp":"Remove application"))){',
                'pso_desc_add((SDL_Rect){530,590,860,64},package_managed(s->context_app)?"Uninstall the .psoapp package.":"Remove this application entry.");\n    if(pso_button(p,(SDL_Rect){530,590,860,64},tv_tr(package_managed(s->context_app)?"Uninstall .psoapp":"Remove application"))){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,340,860,76},tv_tr("Add application"))){',
                'pso_desc_add((SDL_Rect){530,340,860,76},"Create a new application entry at this grid position.");\n   if(pso_button(p,(SDL_Rect){530,340,860,76},tv_tr("Add application"))){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,450,860,76},tv_tr("Install .psoapp"))&&package_begin(p,s->context_position)){',
                'pso_desc_add((SDL_Rect){530,450,860,76},"Install a .psoapp package at this grid position.");\n   if(pso_button(p,(SDL_Rect){530,450,860,76},tv_tr("Install .psoapp"))&&package_begin(p,s->context_position)){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,320+i*80,860,64},label)){',
                'pso_desc_add((SDL_Rect){530,320+i*80,860,64},"Assign this application to the slot.");\n   if(pso_button(p,(SDL_Rect){530,320+i*80,860,64},label)){')
ui = ui.replace('if(pso_button(p,(SDL_Rect){530,d<0?410:500,860,70},tv_tr(d<0?"Remove empty last page":"Add page"))){',
                'pso_desc_add((SDL_Rect){530,d<0?410:500,860,70},d<0?"Remove the last empty app page.":"Add a new empty app page.");\n    if(pso_button(p,(SDL_Rect){530,d<0?410:500,860,70},tv_tr(d<0?"Remove empty last page":"Add page"))){')
ui = ui.replace('pso_choice(p,(SDL_Rect){530,340,860,74},tv_tr("Keyboard mode"),modes,3,&s->keyboard_mode);',
                'pso_choice(p,(SDL_Rect){530,340,860,74},tv_tr("Keyboard mode"),modes,3,&s->keyboard_mode);\n   pso_desc_add((SDL_Rect){530,340,860,74},"Keyboard input behavior: automatic, virtual or physical.");')
# All sliders get hold-to-accelerate stepping.
ui = ui.replace('pso_slider(', 'pso_slider5(')
(dest / "launcher.inc").write_text(ui)

assets = dest / "lib/pso-menu/current"
for name in ("assets/fonts", "assets/tv-languages", "presets", "themes", "shaders"):
    shutil.copytree(source / name, assets / name, dirs_exist_ok=True)
for f in (Path(__file__).parent / "fonts").glob("*"):
    if f.is_file():
        shutil.copyfile(f, assets / "assets/fonts" / f.name)
for name in ("assets/pso-glyph-demo-atlas.bmp", "LICENSE", "THIRD_PARTY_NOTICES.md", "REUSE.toml"):
    shutil.copyfile(source / name, assets / name)
shutil.copyfile(source / "assets/local/pso-glyph-reference-0948.bmp",
                assets / "assets/pso-glyph-reference-0948.bmp")
icons = assets / "assets/tv-apps"
icons.mkdir(exist_ok=True)
# App icons shipped with their tools (e.g. tools/twitch-app/icon/twitch.bmp)
for bmp in (Path(__file__).parent.parent / "twitch-app/icon").glob("*.bmp"):
    shutil.copyfile(bmp, icons / bmp.name)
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
