#include "internal.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* Deferred texture destruction.
   SDL queues draw commands and only flushes them at SDL_RenderPresent.
   Destroying a texture that a queued draw still references leaves the
   backend sampling freed/reused memory -> garbage ("infinity") all over
   the canvas. Evicted cache textures are retired here and only destroyed
   once they are certainly older than one rendered frame (>1 s of p->time,
   while presents happen every ~16 ms). */
typedef struct { SDL_Texture *tex; char *key; double t; } RetiredTex;
#define RETIRED_CAP 384
static RetiredTex retired_tex[RETIRED_CAP];
static int retired_n;
static void label_sweep(double now){
    int w=0;
    for(int i=0;i<retired_n;i++){
        if(now-retired_tex[i].t>1.0){
            if(retired_tex[i].tex)SDL_DestroyTexture(retired_tex[i].tex);
            free(retired_tex[i].key);
        }else retired_tex[w++]=retired_tex[i];
    }
    retired_n=w;
}
static void label_retire(SDL_Texture *tex,char *key,double now){
    if(retired_n==RETIRED_CAP){
        if(retired_tex[0].tex)SDL_DestroyTexture(retired_tex[0].tex);
        free(retired_tex[0].key);
        memmove(retired_tex,retired_tex+1,(RETIRED_CAP-1)*sizeof retired_tex[0]);
        retired_n--;
    }
    retired_tex[retired_n++]=(RetiredTex){tex,key,now};
}

void pso_color(Pso *p,SDL_Color c){SDL_SetRenderDrawColor(p->r,c.r,c.g,c.b,c.a);}
void pso_fill(Pso *p,SDL_Rect r,SDL_Color c){r.x+=p->dx;r=pso_ui_rect(p,r);pso_color(p,c);SDL_RenderFillRect(p->r,&r);}
static int inset(int y,int h,int radius){
 int d=y<radius?radius-y-1:y>=h-radius?y-(h-radius):0;
 return radius-(int)sqrt((double)(radius*radius-d*d));
}
static SDL_Point *outline_pts;
static int outline_cap;
static void outline(Pso *p,SDL_Rect r,int k,SDL_Color c){
 r.x+=p->dx;r=pso_ui_rect(p,r);k=(int)lroundf(k*p->ui_scale);if(k<1)k=1;
 if(r.w<2*k||r.h<2*k)return;
 int need=2*r.w+2*r.h;
 if(need>outline_cap){int cap=need*2;SDL_Point *b=realloc(outline_pts,(size_t)cap*sizeof *b);if(!b)return;outline_pts=b;outline_cap=cap;}
 pso_color(p,c);int x=r.x,n=0;
 for(int y=0;y<r.h;y++){int a=inset(y,r.h,k);int l=x+a,rr=x+r.w-1-a;
  if(y==0||y==r.h-1){for(int xx=l;xx<=rr;xx++)outline_pts[n++]=(SDL_Point){xx,r.y+y};}
  else{outline_pts[n++]=(SDL_Point){l,r.y+y};outline_pts[n++]=(SDL_Point){rr,r.y+y};}
 }
 SDL_RenderDrawPoints(p->r,outline_pts,n);
}
static int frame_clamp(int n,int lo,int hi){return n<lo?lo:n>hi?hi:n;}
PsoFrameMaterial pso_frame_material_default(void){return (PsoFrameMaterial){PSO_FRAME_DOUBLE_CYAN,6,0,0,100};}
static PsoFrameMaterial frame_normalize(PsoFrameMaterial m){
 m.style=(PsoFrameStyle)frame_clamp((int)m.style,PSO_FRAME_DOUBLE_CYAN,PSO_FRAME_NONE);
 m.thickness=frame_clamp(m.thickness,2,24);
 m.shadow_depth=frame_clamp(m.shadow_depth,0,64);
 m.shadow_percent=frame_clamp(m.shadow_percent,0,100);
 m.highlight_percent=frame_clamp(m.highlight_percent,0,100);return m;
}
void pso_frame_material(Pso *p,PsoFrameMaterial m){if(p){p->frame_material=frame_normalize(m);p->frame_material_set=true;}}
void pso_frame_material_reset(Pso *p){if(p)p->frame_material_set=false;}
void pso_get_frame_material(Pso *p,PsoFrameMaterial *out){if(out)*out=p&&p->frame_material_set?p->frame_material:pso_frame_material_default();}
static SDL_Color frame_highlight(SDL_Color c,int percent){c.a=(Uint8)((int)c.a*percent/100);return c;}
static void frame_ring(Pso *p,SDL_Rect r,int radius,int i,SDL_Color c){
 if(i<0||r.w<=2*i||r.h<=2*i||!c.a)return;
 outline(p,(SDL_Rect){r.x+i,r.y+i,r.w-2*i,r.h-2*i},radius>i?radius-i:0,c);
}
static void frame_shadow(Pso *p,SDL_Rect r,int radius,int start,int depth,int strength){
 int limit=(r.w<r.h?r.w:r.h)/2-1;
 if(depth>limit-start)depth=limit-start;
 if(depth<=0||strength<=0)return;
 for(int j=0;j<depth;j++){
  float t=1.f-(float)j/depth;
  Uint8 a=(Uint8)(255.f*strength/100.f*t*t);
  frame_ring(p,r,radius,start+j,(SDL_Color){0,0,0,a});
 }
}
static void panel_background(Pso *p,SDL_Rect r,PsoFrameMaterial frame){
 int k=p->material_set?p->material.radius:24;
 if(k>r.w/2)k=r.w/2;
 if(k>r.h/2)k=r.h/2;
 int thickness=p->material_set?p->material.thickness:1+(int)(p->crt.scanlines*3);
 int pitch=p->material_set?pso_material_pitch(p->material):6;
 float contrast=p->material_set?p->material.contrast_percent/100.f:.45f*p->crt.scanlines;
 float gradient=p->material_set?p->material.gradient_percent/100.f:1.f;
 if(frame.style!=PSO_FRAME_NONE)outline(p,(SDL_Rect){r.x+2,r.y+3,r.w,r.h},k,(SDL_Color){0,0,0,110});
 for(int y=0;y<r.h;y++){
  int cut=inset(y,r.h,k);float f=1.f-(float)y/r.h;float light=.72f+.72f*f;
  light=1.f+(light-1.f)*gradient;
  if(y%pitch < thickness)light*=1.f-contrast;
  SDL_Color c=p->theme.fill;c.r=(Uint8)(c.r*light>255?255:c.r*light);c.g=(Uint8)(c.g*light>255?255:c.g*light);c.b=(Uint8)(c.b*light>255?255:c.b*light);
  pso_fill(p,(SDL_Rect){r.x+cut,r.y+y,r.w-2*cut,1},c);
 }
 int width=frame.thickness,limit=(r.w<r.h?r.w:r.h)/2-2;
 if(width>limit)width=limit;
 if(frame.style==PSO_FRAME_DOUBLE_CYAN||frame.style==PSO_FRAME_SILVER){
  bool silver=frame.style==PSO_FRAME_SILVER;
  frame_ring(p,r,k,0,frame_highlight(silver?(SDL_Color){196,207,208,235}:p->theme.edge,frame.highlight_percent));
  frame_ring(p,r,k,1,frame_highlight(silver?(SDL_Color){115,136,140,235}:(SDL_Color){69,152,163,220},frame.highlight_percent));
  for(int i=2;i<width;i++)frame_ring(p,r,k,i,(SDL_Color){6,24,30,225});
  frame_ring(p,r,k,width,frame_highlight(silver?(SDL_Color){124,150,151,240}:p->theme.inner,frame.highlight_percent));
  frame_ring(p,r,k,width+1,frame_highlight(silver?(SDL_Color){50,86,91,200}:(SDL_Color){69,152,163,205},frame.highlight_percent));
  frame_shadow(p,r,k,width+2,frame.shadow_depth,frame.shadow_percent);
 }else if(frame.style==PSO_FRAME_DARK){
  frame_ring(p,r,k,0,frame_highlight((SDL_Color){145,156,158,235},frame.highlight_percent));
  frame_ring(p,r,k,1,(SDL_Color){7,13,16,245});
  for(int i=2;i<=width;i++)frame_ring(p,r,k,i,(SDL_Color){3,10,14,235});
  frame_shadow(p,r,k,width+1,frame.shadow_depth,frame.shadow_percent);
 }else frame_shadow(p,r,k,0,frame.shadow_depth,frame.shadow_percent);
}

typedef struct {
 SDL_Texture *texture;
 int w,h;
 SDL_Color fill,edge,inner;
 PsoPanelMaterial material;
 PsoFrameMaterial frame;
 float ui_scale;
 int scan;
 bool material_set;
} PanelCache;
static PanelCache panel_cache[64];
static int panel_cache_count;

static bool same_color(SDL_Color a,SDL_Color b){return a.r==b.r&&a.g==b.g&&a.b==b.b&&a.a==b.a;}
static bool same_material(PsoPanelMaterial a,PsoPanelMaterial b){return a.thickness==b.thickness&&a.gap_percent==b.gap_percent&&a.contrast_percent==b.contrast_percent&&a.gradient_percent==b.gradient_percent&&a.radius==b.radius;}
static bool same_frame(PsoFrameMaterial a,PsoFrameMaterial b){return a.style==b.style&&a.thickness==b.thickness&&a.shadow_depth==b.shadow_depth&&a.shadow_percent==b.shadow_percent&&a.highlight_percent==b.highlight_percent;}
static bool cache_match(const PanelCache *c,const Pso *p,SDL_Rect r,PsoFrameMaterial frame){
 return c->w==r.w&&c->h==r.h&&same_color(c->fill,p->theme.fill)&&same_color(c->edge,p->theme.edge)&&same_color(c->inner,p->theme.inner)&&c->material_set==p->material_set&&same_material(c->material,p->material)&&same_frame(c->frame,frame)&&c->ui_scale==p->ui_scale&&c->scan==p->crt.scanlines;
}
static void cache_drop(int index,double now){
 if(panel_cache[index].texture)label_retire(panel_cache[index].texture,NULL,now);
 memmove(panel_cache+index,panel_cache+index+1,(size_t)(panel_cache_count-index-1)*sizeof panel_cache[0]);
 panel_cache_count--;
 panel_cache[panel_cache_count]=(PanelCache){0};
}
void pso_panel_cache_flush(void){
 for(int i=0;i<panel_cache_count;i++)if(panel_cache[i].texture)SDL_DestroyTexture(panel_cache[i].texture);
 memset(panel_cache,0,sizeof panel_cache);panel_cache_count=0;
 free(outline_pts);outline_pts=NULL;outline_cap=0;
}
static SDL_Texture *panel_render(Pso *p,SDL_Rect r,PsoFrameMaterial frame){
 float sx=1.f,sy=1.f;
 SDL_RenderGetScale(p->r,&sx,&sy);
 int pw=(int)(r.w*sx),ph=(int)(r.h*sy);
 if(pw<1)pw=1;
 if(ph<1)ph=1;
 SDL_Texture *texture=SDL_CreateTexture(p->r,SDL_PIXELFORMAT_RGBA8888,SDL_TEXTUREACCESS_TARGET,pw,ph);
 if(!texture)return NULL;
 SDL_SetTextureBlendMode(texture,SDL_BLENDMODE_BLEND);
 SDL_SetTextureColorMod(texture,255,255,255);
 SDL_SetTextureAlphaMod(texture,255);
 SDL_Texture *previous=SDL_GetRenderTarget(p->r);
 bool ok=SDL_SetRenderTarget(p->r,texture)==0&&SDL_RenderSetLogicalSize(p->r,r.w,r.h)==0;
 if(ok){
  SDL_SetRenderDrawColor(p->r,0,0,0,0);
  SDL_SetRenderDrawBlendMode(p->r,SDL_BLENDMODE_NONE);
  SDL_RenderClear(p->r);
  SDL_SetRenderDrawBlendMode(p->r,SDL_BLENDMODE_BLEND);
  panel_background(p,(SDL_Rect){0,0,r.w,r.h},frame);
 }
 SDL_SetRenderTarget(p->r,previous);
 if(!ok){SDL_DestroyTexture(texture);return NULL;}
 return texture;
}
static SDL_Texture *panel_cached(Pso *p,SDL_Rect r,PsoFrameMaterial frame){
 for(int i=0;i<panel_cache_count;i++)if(cache_match(&panel_cache[i],p,r,frame))return panel_cache[i].texture;
 if(panel_cache_count==64)cache_drop(0,p->time);
 SDL_Texture *texture=panel_render(p,r,frame);
 if(!texture)return NULL;
 PanelCache *c=&panel_cache[panel_cache_count++];
 *c=(PanelCache){.texture=texture,.w=r.w,.h=r.h,.fill=p->theme.fill,.edge=p->theme.edge,.inner=p->theme.inner,.material=p->material,.frame=frame,.ui_scale=p->ui_scale,.scan=p->crt.scanlines,.material_set=p->material_set};
 return texture;
}
static bool panel_cacheable(const Pso *p,SDL_Rect r){
 return p&&p->r&&r.w>=48&&r.h>=48&&p->dx==0&&p->ui_scale==1.f&&SDL_RenderTargetSupported(p->r);
}
static void panel_impl(Pso *p,SDL_Rect r,const char *title,PsoFrameMaterial frame){
 if(r.w<48||r.h<48)return;
 SDL_Texture *cached=panel_cacheable(p,r)?panel_cached(p,r,frame):NULL;
 if(cached){
  SDL_Rect dst=r;dst.x+=p->dx;dst=pso_ui_rect(p,dst);
  SDL_RenderCopy(p->r,cached,NULL,&dst);
 }else panel_background(p,r,frame);
 if(title&&*title)pso_label(p,r.x+26,r.y+18,title,p->theme.edge);
}
void pso_panel_styled(Pso *p,SDL_Rect r,const char *title,PsoFrameMaterial m){if(p)panel_impl(p,r,title,frame_normalize(m));}
void pso_panel(Pso *p,SDL_Rect r,const char *title){PsoFrameMaterial m;pso_get_frame_material(p,&m);pso_panel_styled(p,r,title,m);}
void pso_panel_light(Pso *p,SDL_Rect r,const char *title){PsoFrameMaterial m;pso_get_frame_material(p,&m);m.style=PSO_FRAME_SILVER;pso_panel_styled(p,r,title,m);}
static void label_impl(Pso *p,int x,int y,const char *s,SDL_Color c,const SDL_Rect *fit){if(!s||!*s)return;label_sweep(p->time);unsigned i;for(i=0;i<128;i++)if(p->cache[i].key&&!strcmp(p->cache[i].key,s))break;
 if(i==128){i=p->next++%128;label_retire(p->cache[i].texture,p->cache[i].key,p->time);p->cache[i].key=NULL;p->cache[i].texture=NULL;SDL_Surface *surface=TTF_RenderUTF8_Blended(p->font,s,(SDL_Color){255,255,255,255});if(!surface)return;p->cache[i].texture=SDL_CreateTextureFromSurface(p->r,surface);p->cache[i].w=surface->w;p->cache[i].h=surface->h;SDL_FreeSurface(surface);if(!p->cache[i].texture)return;p->cache[i].key=malloc(strlen(s)+1);if(p->cache[i].key)strcpy(p->cache[i].key,s);SDL_SetTextureBlendMode(p->cache[i].texture,SDL_BLENDMODE_BLEND);}
 SDL_Texture *t=p->cache[i].texture;SDL_Rect r={x+p->dx+1,y+1,p->cache[i].w,p->cache[i].h};
 if(fit){SDL_Rect target=pso_ui_rect(p,*fit);int w=target.w-4,h=target.h-4;if(w<=0||h<=0||r.w<=0||r.h<=0)return;float scale=fminf(1.f,fminf((float)w/r.w,(float)h/r.h));r.w=(int)(r.w*scale);r.h=(int)(r.h*scale);r.x=target.x+(target.w-r.w)/2+1;r.y=target.y+(target.h-r.h)/2+1;}else{int px,py;pso_ui_point(p,r.x,r.y,&px,&py);r.x=px;r.y=py;}SDL_SetTextureColorMod(t,0,0,0);SDL_SetTextureAlphaMod(t,190);SDL_RenderCopy(p->r,t,NULL,&r);r.x--;r.y--;SDL_SetTextureColorMod(t,c.r,c.g,c.b);SDL_SetTextureAlphaMod(t,c.a);SDL_RenderCopy(p->r,t,NULL,&r);}
void pso_label(Pso *p,int x,int y,const char *s,SDL_Color c){label_impl(p,x,y,s,c,NULL);}
void pso_key_label(Pso *p,SDL_Rect r,const char *s,SDL_Color c){label_impl(p,r.x,r.y,s,c,&r);}
void pso_text(Pso *p,int x,int y,const char *s){pso_label(p,x,y,s,p->theme.text);}
void pso_bar(Pso *p,SDL_Rect r,float f,SDL_Color c){if(r.w<8||r.h<8)return;if(!isfinite(f)||f<0)f=0;if(f>1)f=1;pso_fill(p,r,p->theme.track);int w=(int)((r.w-8)*f);for(int y=0;y<r.h-8;y++){float a=y<(r.h-8)/2?1.f:.65f;SDL_Color shade={(Uint8)(c.r*a),(Uint8)(c.g*a),(Uint8)(c.b*a),c.a};pso_fill(p,(SDL_Rect){r.x+4,r.y+4+y,w,1},shade);}if(w>0)pso_fill(p,(SDL_Rect){r.x+4,r.y+4,w,2},(SDL_Color){220,255,235,180});outline(p,r,1,p->theme.inner);}
void pso_tooltip(Pso *p,SDL_Rect r,const char *s){pso_panel(p,r,NULL);pso_text(p,r.x+24,r.y+24,s);}

/* ---- hold-accelerated slider ----
   Same layout/behavior as upstream pso_slider, but holding LEFT/RIGHT
   past the key-repeat delay steps by 5 instead of 1. */
static int pso_slider_id=-1,pso_slider_dir;
static Uint64 pso_slider_t0,pso_slider_last;
static int pso_wheel_delta(Pso *p,SDL_Rect r){
    if(p->enabled&&p->open<0&&p->wheel&&pso_input_contains(p,r,p->wheel_x,p->wheel_y)){
        int n=p->wheel;p->wheel=0;return n;
    }
    return 0;
}
bool pso_slider5(Pso *p,SDL_Rect r,const char *s,int *v,int lo,int hi){
    int id,old=*v;bool click=p->enabled&&p->pointer_click&&pso_input_contains(p,r,p->pointer_x,p->pointer_y)&&p->open<0;
    bool focus=pso_row(p,r,s,&id);pso_reserve_navigation(p,id,PSO_NAV_HORIZONTAL);if(hi<=lo)return false;
    long long next=*v;int delta=pso_wheel_delta(p,r);if(delta){pso_focus_widget(p,id);next+=delta;}
    /* Remote keys arrive as discrete action pulses (press, then repeats
       ~120 ms apart after a ~400 ms delay). Group pulses closer than
       500 ms into one "hold"; step by 5 once held past ~350 ms. */
    if(focus&&p->open<0){
        int dir=pso_has(p,PSO_RIGHT)?1:pso_has(p,PSO_LEFT)?-1:0;
        if(dir){
            Uint64 now=SDL_GetPerformanceCounter(),freq=SDL_GetPerformanceFrequency();
            if(id!=pso_slider_id||dir!=pso_slider_dir||now-pso_slider_last>freq/2){
                pso_slider_id=id;pso_slider_dir=dir;pso_slider_t0=now;next+=dir;
            }else next+=dir*(now-pso_slider_t0>freq*7/20?5:1);
            pso_slider_last=now;
        }
    }
    int bx=r.x+r.w/2,bw=r.w/2-120;
    if(click)p->actions&=~(1u<<PSO_OK);
    if(bw<12||r.h<8){*v=next<lo?lo:next>hi?hi:(int)next;return old!=*v;}
    const int tw=14,th=r.h<36?r.h:36,ty=r.y+(r.h-th)/2;
    const int bh=r.h<28?r.h:28,by=r.y+(r.h-bh)/2;
    const long long span=(long long)hi-lo;
    int current=*v<lo?lo:*v>hi?hi:*v;
    int center=bx+(int)(((long long)current-lo)*bw/span);
    int px=p->pointer_x-p->dx;
    bool thumb=pso_input_contains(p,(SDL_Rect){center-tw/2,ty,tw,th},p->pointer_x,p->pointer_y);
    bool track=px>=bx&&px<=bx+bw;
    if(click&&(thumb||track)){
        p->pointer_capture=id;
        p->slider_grab_offset=thumb?px-center:0;
        if(!thumb)next=lo+(long long)(px-bx)*span/bw;
    }
    if(p->enabled&&p->open<0&&p->pointer_down&&p->pointer_capture==id&&p->pointer_x>=0&&p->pointer_y>=0){
        int x=px-bx-p->slider_grab_offset;
        if(x<0)x=0;
        if(x>bw)x=bw;
        if(!click||!thumb)next=lo+((long long)x*span+bw/2)/bw;
    }
    *v=next<lo?lo:next>hi?hi:(int)next;
    char b[32];snprintf(b,sizeof b,"%d",*v);pso_text(p,r.x+r.w-96,r.y+6,b);
    pso_bar(p,(SDL_Rect){bx,by,bw,bh},(float)(((double)*v-lo)/((double)hi-lo)),(SDL_Color){108,224,91,255});
    center=bx+(int)((((long long)*v-lo)*bw+span/2)/span);
    SDL_Rect handle={center-tw/2,ty,tw,th};
    bool grabbed=p->enabled&&p->pointer_down&&p->pointer_capture==id;
    SDL_Color color=(grabbed||focus||thumb)&&p->enabled?p->theme.selected:p->theme.edge;
    pso_fill(p,handle,color);
    return old!=*v;
}

/* ---- footer item descriptions ----
   draw() registers {rect, desc} for every interactive control via
   pso_desc_add(); pso_desc_lookup() resolves the focused (then hovered)
   widget rect back to its description for the footer. */
#define PSO_DESC_MAX 256
typedef struct { SDL_Rect r; const char *d; } PsoDescEnt;
static PsoDescEnt pso_descs[PSO_DESC_MAX];
static int pso_desc_n;
void pso_desc_reset(void){pso_desc_n=0;}
void pso_desc_add(SDL_Rect r,const char *d){
    if(d&&pso_desc_n<PSO_DESC_MAX)pso_descs[pso_desc_n++]=(PsoDescEnt){r,d};
}
const char *pso_desc_lookup(Pso *p){
    if(!p)return NULL;
    bool has=p->focus>=0&&p->focus<p->count&&p->focus<128;
    SDL_Rect fr=has?p->rects[p->focus]:(SDL_Rect){0};
    for(int i=0;i<pso_desc_n;i++){
        SDL_Rect *q=&pso_descs[i].r;
        if(has&&q->x==fr.x&&q->y==fr.y&&q->w==fr.w&&q->h==fr.h)return pso_descs[i].d;
    }
    if(p->pointer_x>=0)
        for(int i=0;i<pso_desc_n;i++){
            SDL_Rect *q=&pso_descs[i].r;
            if(p->pointer_x>=q->x&&p->pointer_x<q->x+q->w&&
               p->pointer_y>=q->y&&p->pointer_y<q->y+q->h)return pso_descs[i].d;
        }
    return NULL;
}
