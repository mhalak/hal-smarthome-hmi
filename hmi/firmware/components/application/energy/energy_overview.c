#include "energy_overview.h"
#include "energy_consumer_breakdown.h"
#include "energy_flow_motion.h"
#include "sdkconfig.h"

#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#include "energy_live.h"
#include "product_ui.h"
#endif

enum {
    BG=0x10171F, PANEL=0x151E28, RIM=0x344251, TEXT=0xEDF3F7,
    MUTED=0xA9BCCB, PV=0xEDC35B, HOME=0x49BDE9, GRID=0x65D2A7,
    WARN=0xEDAA53
};
typedef struct { lv_obj_t *circle,*value,*state; } node_t;
static node_t pv,house,grid;
static lv_obj_t *status,*pv_arrow,*grid_arrow,*grid_caption,*consumers,*chart;
static lv_obj_t *scale_hi,*scale_lo,*history_status,*consumer_ring;
static lv_chart_series_t *series[3];

typedef struct {
    lv_obj_t *rail,*dots[ENERGY_MOTION_DOTS];
    energy_motion_direction_t direction;
    uint32_t started;
} flow_motion_t;
static flow_motion_t solar_motion,grid_motion;
static lv_timer_t *motion_timer;

static void motion_draw(flow_motion_t *m,uint32_t now)
{
    const int travel=lv_obj_get_width(m->rail)-4;
    for(unsigned i=0;i<ENERGY_MOTION_DOTS;i++){
        const int x=energy_motion_position(m->direction,
            energy_motion_elapsed(now,m->started),travel,i);
        if(x<0 || travel<8)lv_obj_add_flag(m->dots[i],LV_OBJ_FLAG_HIDDEN);
        else {
            lv_obj_set_x(m->dots[i],x);
            lv_obj_remove_flag(m->dots[i],LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void motion_tick(lv_timer_t *timer)
{
    (void)timer;
    if(lv_screen_active()!=lv_obj_get_screen(solar_motion.rail))return;
    if(solar_motion.direction==ENERGY_MOTION_STOP &&
       grid_motion.direction==ENERGY_MOTION_STOP)return;
    const uint32_t now=lv_tick_get();
    motion_draw(&solar_motion,now);
    motion_draw(&grid_motion,now);
}

static void motion_set(flow_motion_t *m,energy_motion_direction_t direction)
{
    const uint32_t now=lv_tick_get();
    if(m->direction!=direction){
        m->direction=direction;
        m->started=now;
    }
    motion_draw(m,now);
}

static void motion_create(flow_motion_t *m,lv_obj_t *parent,uint32_t color)
{
    m->rail=lv_obj_create(parent);
    lv_obj_remove_style_all(m->rail);
    lv_obj_remove_flag(m->rail,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(m->rail,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(m->rail,lv_pct(100),6);
    for(unsigned i=0;i<ENERGY_MOTION_DOTS;i++){
        lv_obj_t *dot=lv_obj_create(m->rail);
        lv_obj_remove_style_all(dot);
        lv_obj_remove_flag(dot,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(dot,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(dot,4,4);
        lv_obj_set_y(dot,1);
        lv_obj_set_style_radius(dot,LV_RADIUS_CIRCLE,0);
        lv_obj_set_style_bg_color(dot,lv_color_hex(color),0);
        lv_obj_set_style_bg_opa(dot,LV_OPA_COVER,0);
        lv_obj_add_flag(dot,LV_OBJ_FLAG_HIDDEN);
        m->dots[i]=dot;
    }
}


static lv_obj_t *make_label(lv_obj_t *parent,const char *s,uint32_t color,const lv_font_t *font)
{
    lv_obj_t *l=lv_label_create(parent);
    lv_label_set_text(l,s);
    lv_obj_set_style_text_color(l,lv_color_hex(color),0);
    lv_obj_set_style_text_font(l,font,0);
    return l;
}

static lv_obj_t *box(lv_obj_t *parent,uint32_t color,lv_flex_flow_t flow,int pad,int gap)
{
    lv_obj_t *o=lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_radius(o,8,0);
    lv_obj_set_style_pad_all(o,pad,0);
    lv_obj_set_style_pad_gap(o,gap,0);
    lv_obj_set_flex_flow(o,flow);
    return o;
}

static node_t make_node(lv_obj_t *row,const char *name,uint32_t color)
{
    lv_obj_t *o=box(row,BG,LV_FLEX_FLOW_COLUMN,2,2);
    lv_obj_set_size(o,118,118);
    lv_obj_set_style_radius(o,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_border_width(o,3,0);
    lv_obj_set_style_border_color(o,lv_color_hex(RIM),0);
    lv_obj_set_flex_align(o,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    make_label(o,name,MUTED,&lv_font_montserrat_16);
    node_t n={o,make_label(o,"-- kW",color,&lv_font_montserrat_16),
                make_label(o,"Missing",MUTED,&lv_font_montserrat_16)};
    return n;
}

static lv_obj_t *arrow_box(lv_obj_t *row)
{
    lv_obj_t *o=box(row,PANEL,LV_FLEX_FLOW_COLUMN,0,2);
    lv_obj_set_height(o,100);
    lv_obj_set_flex_grow(o,1);
    lv_obj_set_flex_align(o,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    return o;
}

static const char *state_text(energy_display_reading_t r)
{
    if(energy_display_valid(r))return "";
    switch(r.state){
    case ENERGY_DISPLAY_STALE:return "Stale";
    case ENERGY_DISPLAY_INVALID:
    case ENERGY_DISPLAY_VALID:return "Invalid";
    default:return "Missing";
    }
}

static void set_node(node_t n,energy_display_reading_t r,uint32_t color,const char *valid_state)
{
    char s[32];
    energy_format_power(s,sizeof s,r);
    lv_label_set_text(n.value,s);
    const bool valid=energy_display_valid(r);
    lv_obj_set_style_border_color(n.circle,lv_color_hex(valid?color:RIM),0);
    lv_obj_set_style_text_color(n.value,lv_color_hex(valid?color:MUTED),0);
    lv_label_set_text(n.state,valid?valid_state:state_text(r));
}

static void set_arrow(lv_obj_t *o,const char *text,uint32_t color)
{
    lv_label_set_text(o,text);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
}

static void render_ring(const energy_display_data_t *d,bool available)
{
    lv_obj_clean(consumer_ring);
    if(!available)return;
    double cumulative=0.0;
    int previous=0;
    for(size_t i=0;i<d->consumer_count;i++){
        const double share=energy_consumer_share(d,i);
        if(share<=0)continue;
        cumulative+=share;
        const int end=(int)round(cumulative*360.0);
        if(end<=previous)continue;
        lv_obj_t *arc=lv_arc_create(consumer_ring);
        lv_obj_remove_style_all(arc);
        lv_obj_remove_flag(arc,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(arc,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(arc,lv_pct(100),lv_pct(100));
        lv_obj_center(arc);
        lv_arc_set_rotation(arc,270);
        lv_arc_set_bg_angles(arc,previous,end);
        lv_obj_set_style_arc_color(arc,lv_color_hex(energy_consumer_color(d->consumers[i].name)),LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc,6,LV_PART_MAIN);
        lv_obj_set_style_arc_opa(arc,LV_OPA_COVER,LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(arc,false,LV_PART_MAIN);
        previous=end;
    }
}

static void render_consumers(const energy_display_data_t *d)
{
    const bool available=energy_breakdown_available(d);
    render_ring(d,available);
    lv_obj_clean(consumers);
    if(!d->consumers || d->consumer_count==0){
        make_label(consumers,"No consumer data",MUTED,&lv_font_montserrat_16);
        return;
    }
    for(size_t i=0;i<d->consumer_count;i++){
        const energy_display_consumer_t *c=&d->consumers[i];
        lv_obj_t *entry=box(consumers,BG,LV_FLEX_FLOW_COLUMN,5,2);
        lv_obj_set_size(entry,lv_pct(100),LV_SIZE_CONTENT);
        lv_obj_t *row=box(entry,BG,LV_FLEX_FLOW_ROW,0,4);
        lv_obj_set_size(row,lv_pct(100),LV_SIZE_CONTENT);
        const uint32_t color=energy_consumer_color(c->name);
        lv_obj_t *dot=lv_obj_create(row);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot,7,7);
        lv_obj_set_style_radius(dot,LV_RADIUS_CIRCLE,0);
        lv_obj_set_style_bg_color(dot,lv_color_hex(color),0);
        lv_obj_set_style_bg_opa(dot,LV_OPA_COVER,0);
        lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_t *name=make_label(row,c->name?c->name:"Unnamed",TEXT,&lv_font_montserrat_16);
        lv_label_set_long_mode(name,LV_LABEL_LONG_DOT);
        lv_obj_set_width(name,0);
        lv_obj_set_flex_grow(name,1);
        char value[32];
        energy_format_power(value,sizeof value,c->power);
        make_label(row,value,energy_display_valid(c->power)?color:MUTED,&lv_font_montserrat_16);
        const double share=available?energy_consumer_share(d,i):-1;
        if(share>=0){
            lv_obj_t *track=lv_obj_create(entry);
            lv_obj_remove_style_all(track);
            lv_obj_remove_flag(track,LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_size(track,lv_pct(100),4);
            lv_obj_set_style_bg_color(track,lv_color_hex(RIM),0);
            lv_obj_set_style_bg_opa(track,LV_OPA_COVER,0);
            if(share>0){
                lv_obj_t *fill=lv_obj_create(track);
                lv_obj_remove_style_all(fill);
                lv_obj_set_size(fill,lv_pct((int)round(share*100)),4);
                lv_obj_set_style_bg_color(fill,lv_color_hex(color),0);
                lv_obj_set_style_bg_opa(fill,LV_OPA_COVER,0);
            }
        }
    }
}

static int32_t plot_value(energy_display_reading_t r)
{
    return energy_display_valid(r)?(int32_t)round(r.watts):LV_CHART_POINT_NONE;
}

static void render_history(const energy_display_data_t *d)
{
    const int limit=energy_history_limit(d);
    lv_chart_set_range(chart,LV_CHART_AXIS_PRIMARY_Y,-limit,limit);
    lv_label_set_text_fmt(scale_hi,"+%d kW",limit/1000);
    lv_label_set_text_fmt(scale_lo,"-%d kW",limit/1000);
    const size_t count=d->history? (d->history_count<ENERGY_HISTORY_HOURS?
                                  d->history_count:ENERGY_HISTORY_HOURS):0;
    for(size_t i=0;i<ENERGY_HISTORY_HOURS;i++){
        energy_display_hour_t h={0};
        if(i>=ENERGY_HISTORY_HOURS-count)h=d->history[i-(ENERGY_HISTORY_HOURS-count)];
        lv_chart_set_value_by_id(chart,series[0],(uint32_t)i,plot_value(h.pv));
        lv_chart_set_value_by_id(chart,series[1],(uint32_t)i,plot_value(h.house));
        lv_chart_set_value_by_id(chart,series[2],(uint32_t)i,plot_value(h.grid));
    }
    lv_label_set_text(history_status,count?(d->simulated?"Sample history":"Hourly samples"):"No history");
    lv_chart_refresh(chart);
}

void energy_overview_render(const energy_display_data_t *d)
{
    if(!status)return;
    const energy_display_data_t empty={0};
    if(!d)d=&empty;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(d->simulated)d=&empty;
#endif
    lv_label_set_text(status,d->simulated?"SIMULATION - NOT LIVE":
                      "Live Energy");
    lv_obj_set_style_text_color(status,lv_color_hex(d->simulated?WARN:TEXT),0);
    set_node(pv,d->pv,PV,"Solar");
    set_node(house,d->house,HOME,"Load");
    const energy_grid_direction_t dir=energy_grid_direction(d->grid);
    const char *grid_state=dir==ENERGY_DIR_IMPORT?"Import":
                           dir==ENERGY_DIR_EXPORT?"Export":"Zero";
    set_node(grid,d->grid,GRID,grid_state);
    const bool solar_active=energy_display_valid(d->pv)&&d->pv.watts>0;
    set_arrow(pv_arrow,solar_active?LV_SYMBOL_RIGHT:"--",solar_active?PV:RIM);
    set_arrow(grid_arrow,dir==ENERGY_DIR_IMPORT?LV_SYMBOL_LEFT:
              dir==ENERGY_DIR_EXPORT?LV_SYMBOL_RIGHT:"--",
              (dir==ENERGY_DIR_IMPORT||dir==ENERGY_DIR_EXPORT)?GRID:RIM);
    lv_label_set_text(grid_caption,dir==ENERGY_DIR_IMPORT?"Import":
                      dir==ENERGY_DIR_EXPORT?"Export":dir==ENERGY_DIR_ZERO?"Zero":"Unknown");
    motion_set(&solar_motion,energy_pv_motion(d->pv));
    motion_set(&grid_motion,energy_grid_motion(d->grid));
    render_consumers(d);
    render_history(d);
}

#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
static void cycle_bench(lv_event_t *event)
{
    (void)event;
    product_ui_note_input();
    energy_live_next_case();
}
#endif

void energy_overview_create(lv_obj_t *parent)
{
    lv_obj_t *body=box(parent,BG,LV_FLEX_FLOW_COLUMN,0,6);
    lv_obj_set_width(body,lv_pct(100));
    lv_obj_set_flex_grow(body,1);

    lv_obj_t *top=box(body,BG,LV_FLEX_FLOW_ROW,0,8);
    lv_obj_set_size(top,lv_pct(100),186);
    lv_obj_t *flow=box(top,PANEL,LV_FLEX_FLOW_COLUMN,8,4);
    lv_obj_set_height(flow,lv_pct(100));
    lv_obj_set_flex_grow(flow,1);
    lv_obj_t *heading=box(flow,PANEL,LV_FLEX_FLOW_ROW,0,4);
    lv_obj_set_size(heading,lv_pct(100),36);
    lv_obj_set_flex_align(heading,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    status=make_label(heading,"Live Energy",TEXT,&lv_font_montserrat_16);
    lv_obj_set_flex_grow(status,1);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    lv_obj_t *next=lv_button_create(heading);
    lv_obj_set_size(next,124,32);
    lv_obj_center(make_label(next,"Next case",TEXT,&lv_font_montserrat_16));
    lv_obj_add_event_cb(next,cycle_bench,LV_EVENT_CLICKED,NULL);
#endif
    lv_obj_t *row=box(flow,PANEL,LV_FLEX_FLOW_ROW,0,2);
    lv_obj_set_width(row,lv_pct(100));
    lv_obj_set_flex_grow(row,1);
    lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    pv=make_node(row,"PV",PV);
    lv_obj_t *pa=arrow_box(row);
    pv_arrow=make_label(pa,"--",MUTED,&lv_font_montserrat_24);
    motion_create(&solar_motion,pa,PV);
    house=make_node(row,"Home",HOME);
    consumer_ring=lv_obj_create(house.circle);
    lv_obj_remove_style_all(consumer_ring);
    lv_obj_remove_flag(consumer_ring,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(consumer_ring,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(consumer_ring,LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(consumer_ring,lv_pct(100),lv_pct(100));
    lv_obj_center(consumer_ring);
    lv_obj_t *ga=arrow_box(row);
    grid_arrow=make_label(ga,"--",MUTED,&lv_font_montserrat_24);
    motion_create(&grid_motion,ga,GRID);
    grid_caption=make_label(ga,"Unknown",MUTED,&lv_font_montserrat_16);
    grid=make_node(row,"Grid",GRID);

    lv_obj_t *right=box(top,PANEL,LV_FLEX_FLOW_COLUMN,8,4);
    lv_obj_set_size(right,230,lv_pct(100));
    make_label(right,"Consumers",TEXT,&lv_font_montserrat_16);
    consumers=box(right,PANEL,LV_FLEX_FLOW_COLUMN,0,3);
    lv_obj_set_width(consumers,lv_pct(100));
    lv_obj_set_flex_grow(consumers,1);
    lv_obj_add_flag(consumers,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(consumers,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(consumers,LV_SCROLLBAR_MODE_AUTO);

    lv_obj_t *history=box(body,PANEL,LV_FLEX_FLOW_COLUMN,8,3);
    lv_obj_set_width(history,lv_pct(100));
    lv_obj_set_flex_grow(history,1);
    lv_obj_t *legend=box(history,PANEL,LV_FLEX_FLOW_ROW,0,12);
    lv_obj_set_size(legend,lv_pct(100),22);
    make_label(legend,"24h power",TEXT,&lv_font_montserrat_16);
    make_label(legend,"PV",PV,&lv_font_montserrat_16);
    make_label(legend,"Home",HOME,&lv_font_montserrat_16);
    make_label(legend,"Grid",GRID,&lv_font_montserrat_16);
    history_status=make_label(legend,"No history",MUTED,&lv_font_montserrat_16);
    lv_obj_t *plot=box(history,PANEL,LV_FLEX_FLOW_ROW,0,5);
    lv_obj_set_width(plot,lv_pct(100));
    lv_obj_set_flex_grow(plot,1);
    lv_obj_t *axis=box(plot,PANEL,LV_FLEX_FLOW_COLUMN,0,0);
    lv_obj_set_size(axis,88,lv_pct(100));
    lv_obj_set_flex_align(axis,LV_FLEX_ALIGN_SPACE_BETWEEN,LV_FLEX_ALIGN_END,LV_FLEX_ALIGN_CENTER);
    scale_hi=make_label(axis,"+1 kW",MUTED,&lv_font_montserrat_16);
    make_label(axis,"0",MUTED,&lv_font_montserrat_16);
    scale_lo=make_label(axis,"-1 kW",MUTED,&lv_font_montserrat_16);
    chart=lv_chart_create(plot);
    lv_obj_set_height(chart,lv_pct(100));
    lv_obj_set_flex_grow(chart,1);
    lv_obj_set_style_bg_color(chart,lv_color_hex(BG),0);
    lv_obj_set_style_border_color(chart,lv_color_hex(RIM),0);
    lv_obj_set_style_line_color(chart,lv_color_hex(RIM),LV_PART_MAIN);
    lv_obj_set_style_pad_all(chart,0,0);
    lv_obj_set_style_size(chart,0,0,LV_PART_INDICATOR);
    lv_chart_set_type(chart,LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart,ENERGY_HISTORY_HOURS);
    lv_chart_set_div_line_count(chart,5,0);
    const uint32_t colors[]={PV,HOME,GRID};
    for(size_t i=0;i<3;i++)series[i]=lv_chart_add_series(chart,lv_color_hex(colors[i]),LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_t *time=box(history,PANEL,LV_FLEX_FLOW_ROW,0,0);
    lv_obj_set_size(time,lv_pct(100),18);
    lv_obj_set_style_pad_left(time,93,0);
    lv_obj_set_flex_align(time,LV_FLEX_ALIGN_SPACE_BETWEEN,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    make_label(time,"-24h",MUTED,&lv_font_montserrat_16);
    make_label(time,"-12h",MUTED,&lv_font_montserrat_16);
    make_label(time,"Now",MUTED,&lv_font_montserrat_16);

    energy_display_data_t d={0};
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    d.simulated=true;
#endif
    motion_timer=lv_timer_create(motion_tick,80,NULL);
    (void)motion_timer;
    energy_overview_render(&d);
}
