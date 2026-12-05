#include "cabinet_overview.h"
#include "product_ui.h"
#include "sdkconfig.h"
#include <stdint.h>
#include <stdio.h>

enum { BG=0x10171F,CARD=0x151E28,HEADER=0x202B37,BORDER=0x344251,
       TEXT=0xEDF3F7,MUTED=0xA9BCCB,BLUE=0x49BDE9,GREEN=0x65D2A7,YELLOW=0xEDC35B };
enum { RESULT_PAGE_SIZE=12 };
static lv_obj_t *root,*top_temp,*top_link,*top_revision,*banner,*query,*filter_button,
    *results,*result_count,*detail,*keyboard;
static cab_display_data_t current;
static cab_type_t filter=CAB_ANY;
static size_t selected=SIZE_MAX,previous=SIZE_MAX,result_page;

static lv_obj_t *box(lv_obj_t *p,uint32_t color,lv_flex_flow_t flow,int pad,int gap)
{
    lv_obj_t *o=lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_radius(o,5,0);
    lv_obj_set_style_pad_all(o,pad,0);
    lv_obj_set_style_pad_gap(o,gap,0);
    lv_obj_set_flex_flow(o,flow);
    return o;
}
static lv_obj_t *label(lv_obj_t *p,const char *s,uint32_t color)
{
    lv_obj_t *o=lv_label_create(p);
    lv_label_set_text(o,s);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_obj_set_style_text_font(o,&lv_font_montserrat_16,0);
    return o;
}
static lv_obj_t *line(lv_obj_t *p,const char *s,uint32_t color)
{
    lv_obj_t *o=label(p,s,color);
    lv_obj_set_width(o,lv_pct(100));
    lv_label_set_long_mode(o,LV_LABEL_LONG_WRAP);
    return o;
}
static lv_obj_t *button(lv_obj_t *p,const char *s,lv_event_cb_t cb,void *arg)
{
    lv_obj_t *b=lv_button_create(p);
    lv_obj_set_style_bg_color(b,lv_color_hex(HEADER),0);
    lv_obj_set_style_pad_all(b,4,0);
    lv_obj_set_height(b,36);
    lv_obj_t *t=label(b,s,TEXT);
    lv_obj_set_width(t,lv_pct(100));
    lv_label_set_long_mode(t,LV_LABEL_LONG_DOT);
    lv_obj_center(t);
    if(cb)lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,arg);
    return b;
}
static const char *type_name(cab_type_t t)
{
    switch(t){
    case CAB_PHASE:return "Phase";
    case CAB_RCD:return "RCD/FID";
    case CAB_BREAKER:return "Breaker";
    case CAB_RELAY:return "Relay";
    case CAB_METER:return "Meter";
    case CAB_LOAD:return "Load/outlet";
    default:return "All types";
    }
}
static const char *map_name(cab_mapping_t q)
{
    switch(q){
    case CAB_CONFIRMED:return "Confirmed";
    case CAB_UNVERIFIED:return "Unverified";
    case CAB_ABSENT:return "Documented absent";
    default:return "Unknown";
    }
}
static const char *quality_name(cab_quality_t q)
{
    switch(q){
    case CAB_VALID:return "Current";
    case CAB_STALE:return "Stale";
    case CAB_INVALID:return "Invalid";
    case CAB_UNSUPPORTED:return "Unsupported";
    default:return "Unavailable";
    }
}
static void reading_text(char *s,size_t n,const char *name,cab_reading_t v,
                         const char *unit,double lo,double hi)
{
    if(cab_reading_valid(v,lo,hi))snprintf(s,n,"%s: %.1f %s",name,v.value,unit);
    else snprintf(s,n,"%s: -- %s (%s)",name,unit,
        v.quality==CAB_VALID?"Invalid":quality_name(v.quality));
}
static void reading_line(lv_obj_t *p,const char *name,cab_reading_t v,
                         const char *unit,double lo,double hi)
{
    char s[120];reading_text(s,sizeof s,name,v,unit,lo,hi);
    line(p,s,cab_reading_valid(v,lo,hi)?TEXT:MUTED);
}
static void hide_keyboard(void)
{
    if(keyboard)lv_obj_add_flag(keyboard,LV_OBJ_FLAG_HIDDEN);
}
static void render_detail(void);
static void select_asset(lv_event_t *e)
{
    const size_t idx=(size_t)(uintptr_t)lv_event_get_user_data(e);
    if(!current.inventory||idx>=current.inventory->asset_count)return;
    if(idx==selected){hide_keyboard();product_ui_note_input();return;}
    previous=selected;
    selected=idx;
    hide_keyboard();
    product_ui_note_input();
    render_detail();
}
static void back_asset(lv_event_t *e)
{
    (void)e;
    selected=previous;previous=SIZE_MAX;
    product_ui_note_input();
    render_detail();
}
static void asset_button(lv_obj_t *p,const cab_asset_t *a,const char *prefix)
{
    if(!a||!current.inventory)return;
    char s[160];snprintf(s,sizeof s,"%s%s",prefix?prefix:"",a->label);
    lv_obj_t *b=button(p,s,select_asset,(void *)(uintptr_t)(a-current.inventory->assets));
    lv_obj_set_width(b,lv_pct(100));
}
static void meter_readings(lv_obj_t *p,const cab_asset_t *a)
{
    const cab_asset_live_t empty={0};
    const cab_asset_live_t *v=cab_live_find(&current,a->id);
    if(!v)v=&empty;
    const size_t count=cab_meter_branch_count(current.inventory,a->id);
    lv_obj_t *scope=line(p,"",YELLOW);
    lv_label_set_text_fmt(scope,"Measurement scope: %s (%u documented paths)",
        a->location?a->location:"Unknown",(unsigned)count);
    line(p,"Branch measurement; not individual load consumption.",MUTED);
    reading_line(p,"Active power",v->power,"W",-1e9,1e9);
    reading_line(p,"Voltage",v->voltage,"V",0,2000);
    reading_line(p,"Current",v->current,"A",0,100000);
    reading_line(p,"Cumulative energy",v->energy,"kWh",0,1e12);
}
static void meter_preview(lv_obj_t *p,const cab_asset_t *a)
{
    const cab_asset_live_t empty={0};
    const cab_asset_live_t *v=cab_live_find(&current,a->id);
    if(!v)v=&empty;
    reading_line(p,"Branch power",v->power,"W",-1e9,1e9);
    reading_line(p,"Voltage",v->voltage,"V",0,2000);
    reading_line(p,"Current",v->current,"A",0,100000);
    reading_line(p,"Cumulative energy",v->energy,"kWh",0,1e12);
    line(p,"Shared boundary; select meter for scope.",MUTED);
}
static void render_branch(lv_obj_t *p,const cab_branch_t *b)
{
    lv_obj_t *panel=box(p,CARD,LV_FLEX_FLOW_COLUMN,5,4);
    lv_obj_set_size(panel,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_t *title=line(panel,"",BLUE);
    lv_label_set_text_fmt(title,"Path %s | %s",b->id,map_name(b->mapping));
    for(size_t j=0;j<b->step_count;j++){
        const cab_step_t *s=&b->steps[j];
        const cab_asset_t *a=cab_find(current.inventory,s->id);
        char prefix[80];
        snprintf(prefix,sizeof prefix,"%s%s: ",j?LV_SYMBOL_DOWN " ":"",type_name(s->type));
        if(a){
            asset_button(panel,a,prefix);
            if(a->location&&a->type==CAB_LOAD)line(panel,a->location,MUTED);
            if(s->mapping!=CAB_CONFIRMED)line(panel,map_name(s->mapping),YELLOW);
            if(a->type==CAB_METER&&a-current.inventory->assets!=(ptrdiff_t)selected){
                meter_preview(panel,a);
            }
        }else{
            char value[140];snprintf(value,sizeof value,"%s: %s",type_name(s->type),map_name(s->mapping));
            line(panel,value,MUTED);
        }
        for(size_t k=0;k<b->ct_count;k++){
            const cab_meter_link_t *m=&b->ct[k];
            if(!cab_id_eq(m->monitored_id,s->id))continue;
            const cab_asset_t *meter=cab_find(current.inventory,m->meter_id);
            lv_obj_t *ct=box(panel,HEADER,LV_FLEX_FLOW_COLUMN,4,2);
            lv_obj_set_size(ct,lv_pct(100),LV_SIZE_CONTENT);
            line(ct,"CT measurement at this point (not series wiring)",BLUE);
            line(ct,map_name(m->mapping),m->mapping==CAB_CONFIRMED?MUTED:YELLOW);
            asset_button(ct,meter,"CT meter: ");
            if(meter&&meter-current.inventory->assets!=(ptrdiff_t)selected){
                meter_preview(ct,meter);
            }
        }
    }
}
static void render_detail(void)
{
    lv_obj_clean(detail);
    const cab_inventory_t *inv=current.inventory;
    if(!inv){line(detail,"No verified inventory snapshot available.",YELLOW);return;}
    if(selected>=inv->asset_count){line(detail,"Search and select an asset to inspect documented connections.",MUTED);return;}
    const cab_asset_t *a=&inv->assets[selected];
    if(previous<inv->asset_count){
        lv_obj_t *b=button(detail,"Back to previous asset",back_asset,NULL);
        lv_obj_set_width(b,lv_pct(100));
    }
    lv_obj_t *title=line(detail,a->label,BLUE);
    lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);
    line(detail,type_name(a->type),MUTED);
    if(a->location)line(detail,a->location,TEXT);
    line(detail,"Inventory: documented connections, not proof of isolation.",YELLOW);
    if(a->type==CAB_RELAY){
        const cab_asset_live_t *v=cab_live_find(&current,a->id);
        lv_obj_t *s=line(detail,"",TEXT);
        lv_label_set_text_fmt(s,"Reported relay state: %s",cab_relay_known(v)?
            (v->relay_on?"ON":"OFF"):v?quality_name(v->relay_quality):"Unavailable");
        line(detail,"Manual commands disabled.",YELLOW);
    }
    if(a->type==CAB_METER)meter_readings(detail,a);
    size_t count=0;
    for(size_t i=0;i<inv->branch_count;i++)if(cab_branch_contains(&inv->branches[i],a->id)){
        render_branch(detail,&inv->branches[i]);count++;
    }
    if(!count)line(detail,"No documented connection path for this asset.",MUTED);
}
static void render_results(void);
static void change_page(lv_event_t *e)
{
    const intptr_t delta=(intptr_t)lv_event_get_user_data(e);
    if(delta<0&&result_page)result_page--;
    else if(delta>0)result_page++;
    product_ui_note_input();
    render_results();
}
static void render_results(void)
{
    lv_obj_clean(results);
    const cab_inventory_t *inv=current.inventory;
    const char *q=lv_textarea_get_text(query);
    size_t total=0;
    if(inv)for(size_t i=0;i<inv->asset_count;i++)
        if(cab_match(&inv->assets[i],q,filter))total++;
    if(result_page>=(total?((total-1)/RESULT_PAGE_SIZE+1):1))result_page=0;
    lv_label_set_text_fmt(result_count,"%u matches",(unsigned)total);
    if(!inv){line(results,"Inventory unavailable",MUTED);return;}
    if(!total){line(results,"No matches",MUTED);return;}
    size_t pos=0,shown=0;
    for(int rank=2;rank>=1;rank--)for(size_t i=0;i<inv->asset_count;i++){
        const cab_asset_t *a=&inv->assets[i];
        if(cab_match(a,q,filter)!=rank)continue;
        if(pos++<result_page*RESULT_PAGE_SIZE||shown>=RESULT_PAGE_SIZE)continue;
        char prefix[40];snprintf(prefix,sizeof prefix,"%s: ",type_name(a->type));
        asset_button(results,a,prefix);shown++;
        if(a->location&&a->type==CAB_LOAD)line(results,a->location,MUTED);
    }
    if(result_page){
        lv_obj_t *b=button(results,"Previous results",change_page,(void *)(intptr_t)-1);
        lv_obj_set_width(b,lv_pct(100));
    }
    if((result_page+1)*RESULT_PAGE_SIZE<total){
        lv_obj_t *b=button(results,"More results",change_page,(void *)(intptr_t)1);
        lv_obj_set_width(b,lv_pct(100));
    }
}
static void query_changed(lv_event_t *e)
{
    (void)e;
    result_page=0;
    product_ui_note_input();
    render_results();
}
static void show_keyboard(lv_event_t *e)
{
    (void)e;
    product_ui_note_input();
    lv_obj_remove_flag(keyboard,LV_OBJ_FLAG_HIDDEN);
}
static void keyboard_done(lv_event_t *e)
{
    (void)e;hide_keyboard();product_ui_note_input();
}
static void cycle_filter(lv_event_t *e)
{
    (void)e;
    filter=filter==CAB_LOAD?CAB_ANY:(cab_type_t)(filter+1);
    lv_label_set_text(lv_obj_get_child(filter_button,0),type_name(filter));
    result_page=0;
    product_ui_note_input();
    render_results();
}
void cabinet_overview_close_details(void)
{
    if(!root)return;
    hide_keyboard();
    if(previous!=SIZE_MAX){selected=previous;previous=SIZE_MAX;render_detail();}
}
void cabinet_overview_render(const cab_display_data_t *d)
{
    if(!root)return;
    const cab_display_data_t empty={0};
    if(!d)d=&empty;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(d->simulated)d=&empty;
#endif
    const cab_inventory_t *old=current.inventory;
    current=*d;
    if(!cab_inventory_valid(current.inventory))current.inventory=NULL;
    if(old!=current.inventory){selected=previous=SIZE_MAX;result_page=0;}
    lv_label_set_text(banner,current.simulated?"SIMULATION - NOT LIVE":"Cabinet service - read only");
    lv_obj_set_style_text_color(banner,lv_color_hex(current.simulated?YELLOW:MUTED),0);
    char s[120];reading_text(s,sizeof s,"Cabinet internal",current.cabinet_temperature,"C",-40,125);
    lv_label_set_text(top_temp,s);
    lv_label_set_text_fmt(top_link,"Gateway: %s",current.connection_quality==CAB_VALID?
        (current.connected?"Connected":"Disconnected"):quality_name(current.connection_quality));
    lv_label_set_text_fmt(top_revision,"Inventory: %s | %s",current.inventory?
        current.inventory->revision:"Unavailable",current.inventory?map_name(current.inventory->mapping):"Unknown");
    render_results();render_detail();
}
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#define V(x) {CAB_VALID,(x)}
static const cab_asset_t assets[]={
    {"sample_p1","L1",NULL,NULL,CAB_PHASE},{"sample_p3","L1/L2/L3",NULL,NULL,CAB_PHASE},
    {"sample_f","FID 1",NULL,NULL,CAB_RCD},{"sample_b","B 2",NULL,NULL,CAB_BREAKER},
    {"sample_r","R150","relay 150",NULL,CAB_RELAY},{"sample_m","M 1","meter","Shared kitchen branch",CAB_METER},
    {"sample_x1","X150","coffee","Kitchen",CAB_LOAD},{"sample_x2","X150A","kettle","Kitchen",CAB_LOAD},
    {"sample_b2","B 3",NULL,NULL,CAB_BREAKER},{"sample_x3","X 2","socket","Hall",CAB_LOAD},
    {"sample_b3","B 4",NULL,NULL,CAB_BREAKER},{"sample_ct","M 2","CT meter","Garage three-phase branch",CAB_METER},
    {"sample_x4","X 3","load","Garage",CAB_LOAD}
};
#define S(id,type) {id,type,CAB_CONFIRMED}
static const cab_step_t a[]={S("sample_p1",CAB_PHASE),S("sample_f",CAB_RCD),S("sample_b",CAB_BREAKER),
    S("sample_m",CAB_METER),S("sample_r",CAB_RELAY),S("sample_x1",CAB_LOAD)};
static const cab_step_t b[]={S("sample_p1",CAB_PHASE),S("sample_f",CAB_RCD),S("sample_b",CAB_BREAKER),
    S("sample_m",CAB_METER),S("sample_r",CAB_RELAY),S("sample_x2",CAB_LOAD)};
static const cab_step_t c[]={S("sample_p1",CAB_PHASE),S("sample_f",CAB_RCD),S("sample_b2",CAB_BREAKER),
    {NULL,CAB_METER,CAB_ABSENT},{NULL,CAB_RELAY,CAB_ABSENT},S("sample_x3",CAB_LOAD)};
static const cab_step_t d[]={S("sample_p3",CAB_PHASE),{NULL,CAB_RCD,CAB_UNKNOWN},S("sample_b3",CAB_BREAKER),
    {NULL,CAB_RELAY,CAB_UNKNOWN},S("sample_x4",CAB_LOAD)};
#undef S
static const cab_meter_link_t ct[]={{"sample_ct","sample_b3",CAB_UNVERIFIED}};
static const cab_branch_t paths[]={
    {"A",a,sizeof a/sizeof a[0],NULL,0,CAB_CONFIRMED},
    {"B",b,sizeof b/sizeof b[0],NULL,0,CAB_CONFIRMED},
    {"C",c,sizeof c/sizeof c[0],NULL,0,CAB_CONFIRMED},
    {"D",d,sizeof d/sizeof d[0],ct,1,CAB_UNVERIFIED}
};
static const cab_inventory_t fixture={"BENCH v1",CAB_UNVERIFIED,assets,sizeof assets/sizeof assets[0],
    paths,sizeof paths/sizeof paths[0]};
static const cab_asset_live_t good[]={
    {.id="sample_r",.relay_quality=CAB_VALID,.relay_on=true},
    {.id="sample_m",.power=V(1240),.voltage=V(231.1),.current=V(5.4),.energy=V(158.2)},
    {.id="sample_ct",.power=V(0),.voltage=V(230),.current=V(0),.energy=V(43)}
};
static const cab_asset_live_t stale[]={
    {.id="sample_r",.relay_quality=CAB_STALE,.relay_on=true},
    {.id="sample_m",.power={CAB_STALE,1240},.energy=V(158.2)}
};
static void bench(unsigned scenario)
{
    cab_display_data_t data={.simulated=true};
    if(scenario!=2){
        data.inventory=&fixture;
        data.live=scenario==0?good:stale;
        data.live_count=scenario==0?sizeof good/sizeof good[0]:sizeof stale/sizeof stale[0];
        data.connection_quality=CAB_VALID;data.connected=scenario==0;
        data.cabinet_temperature=scenario==0?(cab_reading_t)V(28.6):(cab_reading_t){CAB_STALE,28.6};
    }
    cabinet_overview_render(&data);
}
#undef V
static void cycle(lv_event_t *e)
{
    (void)e;
    static unsigned scenario;
    product_ui_note_input();
    bench(++scenario%3);
}
#endif
void cabinet_overview_create(lv_obj_t *parent)
{
    root=box(parent,BG,LV_FLEX_FLOW_COLUMN,0,4);
    lv_obj_set_width(root,lv_pct(100));lv_obj_set_flex_grow(root,1);
    lv_obj_t *top=box(root,CARD,LV_FLEX_FLOW_ROW,2,6);
    lv_obj_set_size(top,lv_pct(100),28);
    banner=label(top,"",MUTED);lv_obj_set_flex_grow(banner,1);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    lv_obj_t *next=button(top,"Next case",cycle,NULL);lv_obj_set_size(next,115,26);
#endif
    lv_obj_t *status=box(root,CARD,LV_FLEX_FLOW_ROW_WRAP,4,10);
    lv_obj_set_size(status,lv_pct(100),LV_SIZE_CONTENT);
    top_temp=label(status,"",BLUE);top_link=label(status,"",TEXT);top_revision=label(status,"",MUTED);
    lv_obj_t *panels=box(root,BG,LV_FLEX_FLOW_ROW,0,5);
    lv_obj_set_width(panels,lv_pct(100));lv_obj_set_flex_grow(panels,1);
    lv_obj_t *left=box(panels,CARD,LV_FLEX_FLOW_COLUMN,5,4);
    lv_obj_set_width(left,lv_pct(36));lv_obj_set_height(left,lv_pct(100));
    query=lv_textarea_create(left);lv_obj_set_width(query,lv_pct(100));
    lv_textarea_set_one_line(query,true);lv_textarea_set_max_length(query,64);
    lv_textarea_set_placeholder_text(query,"Search ID or name");
    lv_obj_add_event_cb(query,query_changed,LV_EVENT_VALUE_CHANGED,NULL);
    lv_obj_add_event_cb(query,show_keyboard,LV_EVENT_CLICKED,NULL);
    filter_button=button(left,"All types",cycle_filter,NULL);lv_obj_set_width(filter_button,lv_pct(100));
    result_count=line(left,"",MUTED);
    results=box(left,BG,LV_FLEX_FLOW_COLUMN,2,4);
    lv_obj_set_width(results,lv_pct(100));lv_obj_set_flex_grow(results,1);
    lv_obj_add_flag(results,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(results,LV_DIR_VER);
    detail=box(panels,CARD,LV_FLEX_FLOW_COLUMN,5,5);
    lv_obj_set_width(detail,0);lv_obj_set_flex_grow(detail,1);lv_obj_set_height(detail,lv_pct(100));
    lv_obj_add_flag(detail,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(detail,LV_DIR_VER);
    keyboard=lv_keyboard_create(root);lv_obj_set_size(keyboard,lv_pct(100),150);
    lv_obj_remove_flag(keyboard,LV_OBJ_FLAG_FLOATING);
    lv_obj_set_align(keyboard,LV_ALIGN_DEFAULT);
    lv_keyboard_set_textarea(keyboard,query);
    lv_obj_add_event_cb(keyboard,keyboard_done,LV_EVENT_READY,NULL);
    lv_obj_add_event_cb(keyboard,keyboard_done,LV_EVENT_CANCEL,NULL);
    hide_keyboard();
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    bench(0);
#else
    cabinet_overview_render(NULL);
#endif
}
