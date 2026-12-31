/* Exercise the real Water page and LVGL hit testing with synthetic data. */
#include "water_overview.h"
#include "hmi_popup.h"
#include "hmi_view_header.h"
#include "product_ui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t frame[800*480*4];
static lv_obj_t *page;
static lv_indev_t *pointer;
static lv_point_t finger;
static bool touching;

static void read_pointer(lv_indev_t *device,lv_indev_data_t *data)
{
    (void)device;
    data->point=finger;
    data->state=touching?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
}

/* Route the entire hold through LVGL. A synthetic event without an input
 * device cannot stand in for contact with the visible button. */
static void touch(lv_obj_t *button)
{
    touching=button!=NULL;
    if(button){
        lv_obj_update_layout(page);
        lv_area_t a;
        lv_obj_get_coords(button,&a);
        finger=(lv_point_t){(a.x1+a.x2)/2,(a.y1+a.y2)/2};
    }
    lv_indev_read(pointer);
}

void product_ui_note_input(void) {}

static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *pixels)
{
    (void)area;
    (void)pixels;
    lv_display_flush_ready(display);
}

static lv_obj_t *find_text(lv_obj_t *o,const char *text)
{
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return NULL;
    if(lv_obj_check_type(o,&lv_label_class)&&strstr(lv_label_get_text(o),text))return o;
    for(uint32_t i=0;i<lv_obj_get_child_count(o);i++){
        lv_obj_t *match=find_text(lv_obj_get_child(o,i),text);
        if(match)return match;
    }
    return NULL;
}

static void tap(int x,int y)
{
    lv_obj_update_layout(page);
    lv_point_t point={x,y};
    lv_obj_t *target=lv_indev_search_obj(page,&point);
    assert(target);
    lv_obj_send_event(target,LV_EVENT_CLICKED,NULL);
}

static lv_obj_t *exact_label(lv_obj_t *o,const char *name);
static void tap_label(const char *text)
{
    lv_obj_update_layout(page);
    lv_obj_t *label=exact_label(page,text);
    if(!label)label=find_text(page,text);
    assert(label);
    lv_area_t a;
    lv_obj_get_coords(label,&a);
    tap((a.x1+a.x2)/2,(a.y1+a.y2)/2);
}

static void capture(lv_display_t *display,const char *path)
{
    lv_refr_now(display);
    FILE *f=fopen(path,"wb");
    assert(f&&fwrite(frame,1,sizeof frame,f)==sizeof frame);
    fclose(f);
}

/* Count the cyan outline in the real rendered button, independently of
 * the gesture clock and the controller's request state. */
static unsigned outline_pixels(lv_display_t *display,lv_obj_t *button)
{
    lv_refr_now(display);
    lv_area_t a;
    lv_obj_get_coords(button,&a);
    unsigned count=0;
    for(int y=a.y1;y<=a.y2;y++)for(int x=a.x1;x<=a.x2;x++){
        const uint8_t *p=frame+4*(800*y+x);
        if(p[0]==0xFF && p[1]==0xE1 && p[2]==0x70)count++;
    }
    return count;
}

static int regen_count;
static product_regen_state_t regen_state=PRODUCT_REGEN_READY;
static product_regen_state_t poll_regen(void){return regen_state;}
static bool submit_regen(void)
{
    regen_count++;
    regen_state=PRODUCT_REGEN_PENDING;
    return true;
}

static unsigned recorded_slot,service_calls;
static product_regen_state_t service_state=PRODUCT_REGEN_READY;
static product_service_log_t sample_log={
    .valid=true,.count=3,.mask=15,
    .rows={"1I202610121200","2I202610121200","3I202610121200"}};
static bool record_service(unsigned slot)
{
    service_calls++;
    recorded_slot=slot;
    service_state=PRODUCT_REGEN_PENDING;
    return true;
}
static product_regen_state_t poll_service(unsigned slot,product_service_log_t *history)
{
    assert(slot>=1 && slot<=4);
    if(history)*history=sample_log;
    return service_state;
}

static int check_sensor(const char *name,const char *state)
{
    lv_obj_t *sensor=find_text(page,name);
    assert(sensor && !strcmp(lv_label_get_text(sensor),name));
    lv_obj_t *row=lv_obj_get_parent(sensor);
    lv_obj_t *badge=find_text(row,state);
    assert(badge && lv_obj_get_x2(sensor)<lv_obj_get_x(badge));
    assert(lv_obj_get_x2(badge)>=lv_obj_get_content_width(row)-2);
    assert(lv_obj_get_y2(sensor)<=lv_obj_get_content_height(row));
    if(strcmp(state,"UNKNOWN"))assert(lv_obj_get_height(row)<=34);
    return lv_obj_get_x2(badge);
}

static void check_record(lv_obj_t *list,int i,const char *item,const char *action,
                         const char *date,const char *time)
{
    lv_obj_t *row=lv_obj_get_child(list,i);
    assert(row && lv_obj_get_y2(row)<lv_obj_get_content_height(list));
    lv_obj_t *subject=find_text(row,item),*event=find_text(row,action);
    lv_obj_t *day=find_text(row,date),*clock=find_text(row,time);
    assert(subject && event && day && clock);
    assert(lv_obj_get_x2(subject)<lv_obj_get_x(event) && lv_obj_get_x2(day)<lv_obj_get_x(clock));
    assert(lv_obj_get_y2(subject)<lv_obj_get_y(day) && lv_obj_get_y2(event)<lv_obj_get_y(clock));
    assert(lv_obj_get_x2(event)==lv_obj_get_x2(clock));
}

static int on_count,off_count,disarm_count,press_count,hold_count,release_count;
static product_valve_state_t result=PRODUCT_VALVE_READY;
static product_valve_state_t poll_test(void){return result;}
static bool submit_test(product_valve_command_t cmd){
    if(cmd==PRODUCT_VALVE_OPEN_PRESS){press_count++;return true;}
    if(cmd==PRODUCT_VALVE_HOLD){hold_count++;return true;}
    if(cmd==PRODUCT_VALVE_RELEASE){release_count++;return true;}
    if(cmd==PRODUCT_VALVE_DISARM)disarm_count++;
    else if(cmd==PRODUCT_VALVE_ON)on_count++;else off_count++;
    result=PRODUCT_VALVE_PENDING;
    return true;
}

static product_service_log_t window_log={
    .valid=true,.count=3,.mask=7,
    .rows={"1I202610121200","2I202610121200","3R202610121200"}};
static product_regen_state_t poll_window(unsigned slot,product_service_log_t *history)
{
    (void)slot;
    if(history)*history=window_log;
    return PRODUCT_REGEN_BLOCKED;
}

static void check_filter_window(lv_display_t *display,gmr_water_t w,bool save)
{
    static const product_service_port_t port={.poll=poll_window,.submit=record_service};
    product_ui_bind_maintenance(&port);
    w.total_m3=1.675;
    w.position=GMR_VALVE_OPEN;
    w.relay=GMR_RELAY_ON;
    for(unsigned i=0;i<3;i++){
        w.filters[i].valid&=~(GMR_FILTER_VOLUME|GMR_FILTER_LITRES);
        w.filters[i].age_pct=i==2?109.44:54.72;
        w.filters[i].age_days=197;
        w.filters[i].lifetime_days=i==2?180:360;
        w.filters[i].capacity_l=i==2?12000:24000;
    }
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    lv_obj_t *model=find_text(page,"PP50M20BB");
    assert(model && !strcmp(lv_label_get_text(model),"PP50M20BB"));
    lv_obj_t *row=lv_obj_get_parent(model);
    lv_obj_t *card=lv_obj_get_parent(lv_obj_get_parent(row));
    assert(find_text(row,"675/24000 L") && find_text(row,"197/360 d") && find_text(row,"55%*"));
    assert(find_text(page,"109%*") && find_text(page,"OVERDUE") && find_text(page,"OK"));
    assert(!find_text(page,"--/24000 L"));
    for(unsigned i=0;i<4;i++){
        lv_obj_t *cell=lv_obj_get_child(row,i);
        const char *s=lv_label_get_text(cell);
        assert(lv_text_get_width(s,strlen(s),lv_obj_get_style_text_font(cell,0),0)<=lv_obj_get_width(cell));
    }
    if(save)capture(display,"water-partial.bgrx");
    lv_obj_t *badge=lv_obj_get_child(card,0);
    assert(find_text(badge,"1"));
    lv_area_t a;
    lv_obj_get_coords(badge,&a);
    tap((a.x1+a.x2)/2,(a.y1+a.y2)/2);
    assert(find_text(page,"675.0 / 24000 L") && find_text(page,"Measured since first meter reading."));
    tap_label(LV_SYMBOL_CLOSE);
    strcpy(window_log.rows[window_log.count++],"1I202610121200");
    strcpy(window_log.rows[0],"1R202610151201");
    water_overview_snapshot(&w);
    assert(find_text(row,"--/24000 L") && find_text(page,"675/24000 L"));
    window_log.valid=false;
    water_overview_snapshot(&w);
    assert(!find_text(page,"675/24000 L"));
    product_ui_bind_maintenance(NULL);
}

static lv_obj_t *exact_label(lv_obj_t *o,const char *name)
{
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return NULL;
    if(lv_obj_check_type(o,&lv_label_class) && lv_obj_check_type(lv_obj_get_parent(o),&lv_button_class)
       && !strcmp(lv_label_get_text(o),name))return o;
    for(uint32_t i=0;i<lv_obj_get_child_count(o);i++){
        lv_obj_t *l=exact_label(lv_obj_get_child(o,i),name);
        if(l)return l;
    }
    return NULL;
}
static void check_action(const char *caption)
{
    lv_obj_t *action=exact_label(page,caption);
    assert(action && lv_obj_has_state(lv_obj_get_parent(action),LV_STATE_DISABLED));
}

int main(int argc,char **argv)
{
    assert(argc==2 || argc==4 || argc==5);
    lv_init();
    lv_display_t *display=lv_display_create(800,480);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display,frame,NULL,sizeof frame,LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display,flush);
    pointer=lv_indev_create();
    lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer,read_pointer);
    page=lv_screen_active();
    lv_obj_remove_style_all(page);
    lv_obj_set_flex_flow(page,LV_FLEX_FLOW_COLUMN);
    water_overview_create(page);
    for(int node=0;node<8;node++){
        tap(50+100*node,96);
        assert(find_text(page,LV_SYMBOL_CLOSE)&&find_text(page,"Next case"));
        tap_label(LV_SYMBOL_CLOSE);
        assert(!find_text(page,LV_SYMBOL_CLOSE));
    }
    tap_label("F2");
    assert(find_text(page,"Sample cartridge"));
    check_action("Replace filter");
    capture(display,argv[1]);
    tap(400,220);
    assert(find_text(page,LV_SYMBOL_CLOSE));
    tap(50,96);
    assert(!find_text(page,LV_SYMBOL_CLOSE));

    gmr_water_t w={.state=GMR_WATER_LIVE,
        .gateway={.ready=GMR_GUARD_YES,.locked=GMR_GUARD_NO,.lock_pending=GMR_GUARD_NO,
                  .open_pending=GMR_GUARD_NO,.open_permitted=GMR_GUARD_NO},
        .protection=GMR_PROTECTION_DISARMED,.group_leak=GMR_WATER_DRY,.position=GMR_VALVE_CLOSED,.relay=GMR_RELAY_OFF,
        .leak=GMR_WATER_DRY,.valid=GMR_WATER_FLOW|GMR_WATER_TOTAL,.total_m3=120,
        .softener={.valid=GMR_SOFT_SALT|GMR_SOFT_PROGRESS,.salt_pct=62,.regen_pct=35}};
    for(int i=0;i<3;i++){
        w.filters[i]=(gmr_water_filter_t){
            .enabled=GMR_FILTER_VOLUME|GMR_FILTER_AGE,
            .valid=GMR_FILTER_VOLUME|GMR_FILTER_AGE|GMR_FILTER_LITRES|GMR_FILTER_DAYS|
                   GMR_FILTER_CAPACITY|GMR_FILTER_LIFETIME,
            .volume_pct=i==0?105:25,.age_pct=i==1?95:40,.volume_l=i==0?5250:1250,
            .capacity_l=5000,.age_days=i==1?171:72,.lifetime_days=180};
    }
    strcpy(w.filters[0].model,"PP50M20BB");
    strcpy(w.filters[1].model,"PP5M20BB");
    strcpy(w.filters[2].model,"BL20BB");
    /* A late meter must not hide independent filter, softener or service data. */
    gmr_water_t split={.state=GMR_WATER_HELD,.valid=GMR_WATER_FLOW,.flow_lpm=1.5,
        .fresh_sections=(1u<<GMR_WATER_FILTERS)|(1u<<GMR_WATER_DETAILS)|(1u<<GMR_WATER_HISTORY),
        .softener={.status=GMR_SOFT_HOLIDAY},.history={.valid=true,.count=1,.rows={"1I202606161200"}}};
    split.filters[0]=w.filters[2];
    water_overview_snapshot(&split);
    lv_obj_update_layout(page);
    assert(find_text(page,"LAST") && find_text(page,"OK") && find_text(page,"Installed"));
    split.state=GMR_WATER_STALE;
    split.valid=0;
    water_overview_snapshot(&split);
    lv_obj_update_layout(page);
    assert(find_text(page,"OFFLINE") && find_text(page,"HOLIDAY") && find_text(page,"OK"));
    assert(find_text(page,"Installed") && !find_text(page,"DRY"));
    split.history.count=0;
    water_overview_snapshot(&split);
    lv_obj_update_layout(page);
    assert(find_text(page,"No service records"));
    split.history.valid=false;
    split.fresh_sections&=~(1u<<GMR_WATER_HISTORY);
    water_overview_snapshot(&split);
    lv_obj_update_layout(page);
    assert(find_text(page,"Log unavailable") && !find_text(page,"No service records"));
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    if(argc>=4)capture(display,argv[2]);
    assert(find_text(page,"5250/5000 L") && find_text(page,"72/180 d"));
    assert(find_text(page,"105%") && find_text(page,"OVERDUE"));
    gmr_water_t missing=w;
    missing.filters[0].valid&=~(GMR_FILTER_VOLUME|GMR_FILTER_LITRES);
    missing.filters[0].age_pct=54.72;
    missing.filters[0].age_days=197;
    missing.filters[0].lifetime_days=360;
    water_overview_snapshot(&missing);
    assert(find_text(page,"--/5000 L") && find_text(page,"197/360 d"));
    assert(find_text(page,"55%*") && find_text(page,"OK") && find_text(page,"* Incomplete data"));
    water_overview_snapshot(&w);
    assert(!find_text(page,"* Incomplete data"));
    lv_obj_update_layout(page);
    assert(find_text(page,"50 \xc2\xb5m") && find_text(page,"Carbon"));
    tap_label("PP50M20BB");
    assert(find_text(page,"5250.0 / 5000 L") && find_text(page,"72 / 180 days"));
    check_action("Replace filter");
    if(argc>=4)capture(display,argv[3]);
    tap_label(LV_SYMBOL_CLOSE);
    tap_label("Valve");
    check_action("Open");
    assert(!exact_label(page,"Close"));
    tap_label(LV_SYMBOL_CLOSE);
    const product_valve_port_t test_port={submit_test,poll_test,true,false};
    product_ui_bind_main_valve(&test_port);
    tap_label("Valve");
    assert(!on_count && !off_count);
    assert(exact_label(page,"Open") && !exact_label(page,"Close"));
    assert(!exact_label(page,"ON") && !exact_label(page,"OFF"));
    lv_obj_t *open_button=lv_obj_get_parent(exact_label(page,"Open"));
    assert((lv_color_to_u32(lv_obj_get_style_bg_color(open_button,0))&0xFFFFFF)==0x13784C);
    if(argc==5)capture(display,argv[4]);
    check_action("Open");
    tap_label("Open");
    assert(!on_count && !off_count);
    w.relay=GMR_RELAY_ON;
    water_overview_snapshot(&w);
    assert(!exact_label(page,"Open") && exact_label(page,"Close"));
    lv_obj_t *close_button=lv_obj_get_parent(exact_label(page,"Close"));
    assert((lv_color_to_u32(lv_obj_get_style_bg_color(close_button,0))&0xFFFFFF)==0xB63340);
    tap_label("Close");
    check_action("Close");
    lv_obj_send_event(open_button,LV_EVENT_CLICKED,NULL);
    lv_obj_send_event(close_button,LV_EVENT_CLICKED,NULL);
    assert(!on_count && off_count==1);
    result=PRODUCT_VALVE_OBSERVED;
    water_overview_poll_valve();
    assert(!find_text(page,"Relay confirmed"));
    w.relay=GMR_RELAY_OFF;
    water_overview_snapshot(&w);
    assert(find_text(page,"Relay confirmed"));
    tap_label(LV_SYMBOL_CLOSE);
    tap_label("Filter 1");
    assert(!exact_label(page,"Open") && !exact_label(page,"Close"));
    w.leak=GMR_WATER_WET;
    water_overview_snapshot(&w);
    assert(find_text(page,"LEAK DETECTED"));
    tap_label(LV_SYMBOL_CLOSE);
    tap_label("Valve");
    assert(find_text(page,"CLOSED (feedback)"));
    check_action("Open");
    w.relay=GMR_RELAY_ON;
    water_overview_snapshot(&w);
    tap_label("Close");
    w.relay=GMR_RELAY_OFF;
    assert(!on_count && off_count==2);
    result=PRODUCT_VALVE_UNKNOWN;
    w.state=GMR_WATER_STALE;
    water_overview_snapshot(&w);
    assert(!exact_label(page,"Open") && !exact_label(page,"Close"));
    w.state=GMR_WATER_LIVE;
    w.leak=GMR_WATER_UNKNOWN;
    water_overview_snapshot(&w);
    check_action("Open");
    lv_obj_send_event(open_button,LV_EVENT_CLICKED,NULL);
    assert(!on_count && off_count==2);
    w.flow_lpm=4;
    water_overview_snapshot(&w);
    assert(find_text(page,"Flow detected with valve closed."));
    tap_label(LV_SYMBOL_CLOSE);
    w.position=GMR_VALVE_UNKNOWN;
    w.flow_lpm=0;
    w.relay=GMR_RELAY_OFF;
    w.gateway.open_permitted=w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    w.gateway.locked=GMR_GUARD_YES;
    w.protection=GMR_PROTECTION_ARMED;
    result=PRODUCT_VALVE_READY;
    water_overview_snapshot(&w);

    tap_label("Valve");
    assert(!find_text(page,"Physical position") && find_text(page,"Armed"));
    assert(!exact_label(page,"Open") && !exact_label(page,"Close"));
    check_action("DISARM");
    w.leak=GMR_WATER_WET;
    water_overview_snapshot(&w);
    check_action("DISARM");
    tap_label(LV_SYMBOL_CLOSE);
    if(argc==5)capture(display,"locked.bgrx");
    tap_label("Valve");
    w.leak=GMR_WATER_DRY;
    w.flow_lpm=2;
    water_overview_snapshot(&w);
    assert(find_text(page,"Flow detected with relay OFF."));
    check_action("DISARM");
    w.flow_lpm=0;
    w.valid=GMR_WATER_TOTAL;
    water_overview_snapshot(&w);
    check_action("DISARM");
    w.valid|=GMR_WATER_FLOW;
    water_overview_snapshot(&w);
    assert(!exact_label(page,"Open valve") && exact_label(page,"DISARM"));
    if(argc==5)capture(display,"hold-ready.bgrx");
    tap_label("DISARM");
    assert(!disarm_count && !press_count);
    lv_obj_t *hold=lv_obj_get_parent(exact_label(page,"DISARM"));
    lv_obj_send_event(hold,LV_EVENT_PRESSED,NULL);
    assert(!disarm_count && !press_count);
    touch(hold);
    for(int i=1;i<=98;i++){
        lv_tick_inc(50);
        lv_indev_read(pointer);
    }
    const unsigned filled=outline_pixels(display,hold);
    assert(filled>0);
    touch(NULL);
    assert(press_count==1 && release_count==1 && !disarm_count);
    assert(outline_pixels(display,hold)==filled);
    const int pulses=hold_count;
    lv_timer_handler();
    lv_tick_inc(2400);
    lv_timer_handler();
    water_overview_snapshot(&w);
    const unsigned partial=outline_pixels(display,hold);
    assert(partial>filled/3 && partial<2*filled/3);
    if(argc==5)capture(display,"hold-draining.bgrx");
    assert(hold_count==pulses && !disarm_count);
    touch(hold);
    assert(outline_pixels(display,hold)==partial);
    assert(find_text(page,"Disarm and open in 5"));
    lv_tick_inc(250);
    lv_indev_read(pointer);
    assert(outline_pixels(display,hold)>partial);
    lv_obj_send_event(hold,LV_EVENT_PRESS_LOST,NULL);
    assert(release_count==2);
    assert(!outline_pixels(display,hold));
    touch(NULL);
    touch(hold);
    w.group_leak=GMR_WATER_WET;
    water_overview_snapshot(&w);
    assert(release_count==3 && !disarm_count);
    touch(NULL);
    check_action("DISARM");
    w.group_leak=GMR_WATER_DRY;
    water_overview_snapshot(&w);
    touch(hold);
    for(int i=1;i<=106;i++){
        lv_tick_inc(50);
        lv_indev_read(pointer);
        if(i==52){
            water_overview_snapshot(&w);
            assert(find_text(page,"Disarm and open in 3"));
            if(argc==5)capture(display,"hold-progress.bgrx");
        }
    }
    touch(NULL);
    assert(disarm_count==1 && press_count==4 && release_count==4 && hold_count>=38);
    assert(!on_count && off_count==2 && !exact_label(page,"Open") && !exact_label(page,"Close"));
    assert(find_text(page,"Waiting for AppDaemon"));
    if(argc==5)capture(display,"hold-wait.bgrx");
    result=PRODUCT_VALVE_OBSERVED;
    water_overview_poll_valve();
    assert(find_text(page,"Armed") && !exact_label(page,"Open") && !exact_label(page,"Close"));
    w.protection=GMR_PROTECTION_DISARMED;
    w.gateway.locked=w.gateway.open_permitted=w.gateway.hmi_open_permitted=GMR_GUARD_NO;
    w.relay=GMR_RELAY_ON;
    water_overview_snapshot(&w);
    assert(find_text(page,"Disarmed") && find_text(page,"RELAY ON"));
    assert(find_text(page,"Relay confirmed"));
    assert(!exact_label(page,"DISARM") && !exact_label(page,"Open") && exact_label(page,"Close"));
    if(argc==5)capture(display,"hold-confirmed.bgrx");
    tap_label(LV_SYMBOL_CLOSE);
    w.relay=GMR_RELAY_OFF;
    water_overview_snapshot(&w);
    if(argc==5)capture(display,"manual.bgrx");
    w.relay=GMR_RELAY_ON;
    w.flow_lpm=4.8;
    water_overview_snapshot(&w);
    lv_timer_handler(); /* Establish the flow phase after the virtual hold clock advanced. */
    lv_refr_now(display);
    uint8_t pipe[800*4];
    memcpy(pipe,frame+97*sizeof pipe,sizeof pipe);
    for(int i=0;i<12;i++){
        if(argc==5){
            char file[32];
            snprintf(file,sizeof file,"flow%02d.bgrx",i);
            capture(display,file);
        }
        lv_tick_inc(80);
        lv_timer_handler();
        lv_refr_now(display);
        if(!i)assert(memcmp(pipe,frame+97*sizeof pipe,sizeof pipe));
    }
    assert(!memcmp(pipe,frame+97*sizeof pipe,sizeof pipe));
    w.flow_lpm=0;
    water_overview_snapshot(&w);
    lv_refr_now(display);
    memcpy(pipe,frame+97*sizeof pipe,sizeof pipe);
    lv_tick_inc(160);
    lv_timer_handler();
    lv_refr_now(display);
    assert(!memcmp(pipe,frame+97*sizeof pipe,sizeof pipe));
    w.protection=GMR_PROTECTION_UNKNOWN;
    water_overview_snapshot(&w);
    tap_label("Valve");
    assert(!exact_label(page,"Open") && !exact_label(page,"Close"));
    assert(!exact_label(page,"DISARM"));
    lv_obj_send_event(open_button,LV_EVENT_CLICKED,NULL);
    assert(!on_count);
    tap_label(LV_SYMBOL_CLOSE);
    /* A fresh, locked relay and both permissions permit a new hold. */
    w.gateway.locked=GMR_GUARD_YES;
    w.relay=GMR_RELAY_OFF;
    w.protection=GMR_PROTECTION_ARMED;
    w.gateway.open_permitted=w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    water_overview_snapshot(&w);
    lv_refr_now(display);
    const uint8_t *handle=frame+4*(69*800+150);
    assert(handle[2]>handle[1] && handle[2]>handle[0]);
    if(argc==5)capture(display,"armed.bgrx");
    tap_label("Valve");
    lv_obj_update_layout(page);
    assert(find_text(page,"Protection") && find_text(page,"Armed"));
    assert(!find_text(page,"Not reported") && find_text(page,"Locked"));
    assert(!exact_label(page,"Open") && !exact_label(page,"Close"));
    assert(!lv_obj_has_state(lv_obj_get_parent(exact_label(page,"DISARM")),LV_STATE_DISABLED));
    if(argc==5)capture(display,"hold-armed.bgrx");
    touch(hold);
    tap_label(LV_SYMBOL_CLOSE);
    assert(release_count==5 && disarm_count==1);
    touch(NULL);
    tap_label("Valve");
    touch(hold);
    lv_tick_inc(1001);
    lv_indev_read(pointer);
    assert(release_count==6 && disarm_count==1);
    touch(NULL);
    w.protection=GMR_PROTECTION_DISARMED;
    w.gateway.hmi_open_permitted=GMR_GUARD_NO;
    w.gateway.open_permitted=GMR_GUARD_YES;
    water_overview_snapshot(&w);
    assert(!exact_label(page,"DISARM") && find_text(page,"Eligible")==NULL);
    check_action("Open");
    assert(!exact_label(page,"Close"));
    w.gateway.open_permitted=GMR_GUARD_NO;
    w.gateway.locked=GMR_GUARD_NO;
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    assert(find_text(page,"Disarmed"));
    check_action("Open");
    assert(!exact_label(page,"DISARM"));
    tap_label(LV_SYMBOL_CLOSE);
    lv_refr_now(display);
    assert(handle[1]>handle[2] && handle[1]>handle[0]);
    w.relay=GMR_RELAY_OFF;
    w.softener=(gmr_softener_t){.status=GMR_SOFT_OFFLINE,.valid=GMR_SOFT_ADDED};
    w.group_leak=GMR_WATER_WET;
    water_overview_snapshot(&w);
    tap_label("Valve");
    assert(find_text(page,"LEAK DETECTED"));
    check_action("Open");
    w.protection=GMR_PROTECTION_ARMED;
    w.gateway.locked=GMR_GUARD_YES;
    w.gateway.open_permitted=GMR_GUARD_YES;
    water_overview_snapshot(&w);
    check_action("DISARM");
    assert(!find_text(page,"Eligible"));
    w.group_leak=GMR_WATER_UNKNOWN;
    water_overview_snapshot(&w);
    assert(!find_text(page,"Eligible"));
    w.group_leak=GMR_WATER_DRY;
    water_overview_snapshot(&w);
    assert(!exact_label(page,"Open") && !exact_label(page,"Close"));
    check_action("DISARM");
    assert(find_text(page,"Eligible"));
    if(argc==5)capture(display,"physical.bgrx");
    check_action("DISARM");
    w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    water_overview_snapshot(&w);
    assert(exact_label(page,"DISARM"));
    if(argc==5)capture(display,"request.bgrx");
    touch(hold);
    lv_tick_inc(250);
    lv_indev_read(pointer);
    w.gateway.hmi_open_permitted=GMR_GUARD_UNKNOWN;
    water_overview_snapshot(&w);
    check_action("DISARM");
    assert(release_count==7);
    touch(NULL);
    w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    water_overview_snapshot(&w);
    /* Press lock keeps sending events after a slide. Coming back inside
     * without lifting must not restart or finish the cancelled request. */
    touch(hold);
    const lv_point_t center=finger;
    for(int i=1;i<=22;i++){
        lv_tick_inc(250);
        finger=center;
        if(i==20)finger.x=0;
        lv_indev_read(pointer);
    }
    assert(release_count==8 && press_count==8 && disarm_count==1);
    touch(NULL);
    touch(hold);
    for(int i=1;i<=21;i++){
        lv_tick_inc(250);
        lv_indev_read(pointer);
        assert(disarm_count==(i==21?2:1));
    }
    assert(!on_count && find_text(page,"Waiting for AppDaemon"));
    touch(NULL);
    result=PRODUCT_VALVE_UNKNOWN;
    water_overview_poll_valve();
    assert(find_text(page,"Disarm unconfirmed"));
    touch(hold);
    lv_tick_inc(400);
    lv_indev_read(pointer);
    touch(NULL);
    assert(outline_pixels(display,hold)>0);
    lv_tick_inc(500);
    lv_timer_handler();
    assert(!outline_pixels(display,hold) && disarm_count==2);
    w.gateway.ready=GMR_GUARD_UNKNOWN;
    water_overview_snapshot(&w);
    assert(!find_text(page,"Eligible"));
    tap_label(LV_SYMBOL_CLOSE);
    const product_valve_port_t panel={submit_test,poll_test,true,true};
    product_ui_bind_main_valve(&panel);
    result=PRODUCT_VALVE_READY;
    w.gateway.ready=GMR_GUARD_YES;
    water_overview_snapshot(&w);
    tap_label("Valve");
    assert(exact_label(page,"DISARM") && !exact_label(page,"Open") && !exact_label(page,"Close"));
    w.leak=GMR_WATER_WET;
    water_overview_snapshot(&w);
    check_action("DISARM");
    if(argc==5)capture(display,"leak-blocked.bgrx");
    w.leak=GMR_WATER_DRY;
    w.protection=GMR_PROTECTION_DISARMED;
    w.gateway.locked=w.gateway.open_permitted=w.gateway.hmi_open_permitted=GMR_GUARD_NO;
    w.relay=GMR_RELAY_ON;
    water_overview_snapshot(&w);
    assert(!exact_label(page,"DISARM") && !exact_label(page,"Open valve"));
    assert(exact_label(page,"Close") && !exact_label(page,"Open"));
    lv_obj_update_layout(page);
    assert(lv_obj_get_width(close_button)>=220 && lv_obj_get_height(close_button)>=56);
    if(argc==5)capture(display,"manual-on.bgrx");
    tap_label("Close");
    assert(!on_count && off_count==3 && !exact_label(page,"Open"));
    check_action("Close");
    tap_label("Close");
    assert(!on_count && off_count==3);
    if(argc==5)capture(display,"manual-wait.bgrx");
    result=PRODUCT_VALVE_OBSERVED;
    w.gateway.locked=w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    w.relay=GMR_RELAY_OFF;
    water_overview_snapshot(&w);
    assert(exact_label(page,"Open") && !exact_label(page,"Close"));
    assert(find_text(page,"Ready / Manual lock"));
    lv_obj_update_layout(page);
    assert(lv_obj_get_width(open_button)==lv_obj_get_width(close_button));
    const uint32_t idle_color=lv_color_to_u32(lv_obj_get_style_bg_color(open_button,0));
    lv_obj_add_state(open_button,LV_STATE_PRESSED);
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(open_button,0))!=idle_color);
    lv_obj_remove_state(open_button,LV_STATE_PRESSED);
    /* Late release from the old action cannot activate its opposite. */
    lv_obj_send_event(close_button,LV_EVENT_CLICKED,NULL);
    assert(!on_count && off_count==3);
    w.relay=GMR_RELAY_UNKNOWN;
    water_overview_snapshot(&w);
    assert(!exact_label(page,"Open") && !exact_label(page,"Close"));
    w.relay=GMR_RELAY_OFF;
    water_overview_snapshot(&w);
    if(argc==5)capture(display,"manual-off.bgrx");
    tap_label("Open");
    check_action("Open");
    assert(on_count==1 && off_count==3 && !exact_label(page,"Close"));
    w.protection=GMR_PROTECTION_ARMED;
    w.leak=GMR_WATER_WET;
    water_overview_snapshot(&w);
    lv_obj_send_event(open_button,LV_EVENT_CLICKED,NULL);
    assert(on_count==1 && !exact_label(page,"Open") && !exact_label(page,"Close"));
    w.leak=GMR_WATER_DRY;
    tap_label(LV_SYMBOL_CLOSE);
    tap_label("Softener");
    lv_obj_update_layout(page);
    assert(find_text(page,"Offline") && !find_text(page,"62.0%"));
    if(argc==5)capture(display,"softener.bgrx");
    w.protection=GMR_PROTECTION_DISARMED;
    w.relay=GMR_RELAY_ON;
    w.softener=(gmr_softener_t){.status=GMR_SOFT_REGENERATING,
        .valid=GMR_SOFT_SALT|GMR_SOFT_PROGRESS,.salt_pct=62,.regen_pct=35,.enabled=GMR_SOFT_ON};
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    if(argc==5)capture(display,"regen.bgrx");
    assert(find_text(page,"Regenerating"));
    check_action("Add 20 kg salt");
    assert(find_text(page,"62.0%"));
    static const product_regen_port_t regen={.poll=poll_regen,.submit=submit_regen};
    product_ui_bind_regeneration(&regen);
    water_overview_snapshot(&w);
    check_action("Regenerate");
    assert(find_text(page,"Regeneration active"));
    w.softener.status=GMR_SOFT_ONLINE;
    w.softener.enabled=GMR_SOFT_OFF;
    w.softener.regen_pct=0;
    water_overview_snapshot(&w);
    assert(find_text(page,"Hold 2 s to start"));
    if(argc==5)capture(display,"softener-action.bgrx");
    lv_obj_t *regen_button=lv_obj_get_parent(exact_label(page,"Regenerate"));
    touch(regen_button);
    for(unsigned i=0;i<19;i++){lv_tick_inc(100);touch(regen_button);}
    touch(NULL);
    assert(!regen_count);
    touch(regen_button);
    for(unsigned i=0;i<10;i++){lv_tick_inc(100);touch(regen_button);}
    regen_state=PRODUCT_REGEN_BLOCKED;
    water_overview_poll_valve();
    check_action("Regenerate");
    regen_state=PRODUCT_REGEN_READY;
    water_overview_poll_valve();
    for(unsigned i=0;i<15;i++){lv_tick_inc(100);touch(regen_button);}
    touch(NULL);
    assert(!regen_count);
    touch(regen_button);
    for(unsigned i=0;i<25;i++){lv_tick_inc(100);touch(regen_button);}
    touch(NULL);
    assert(regen_count==1 && find_text(page,"Waiting for HA"));
    check_action("Regenerate");
    regen_state=PRODUCT_REGEN_REQUESTED;
    water_overview_poll_valve();
    assert(find_text(page,"Request accepted") && !find_text(page,"Regeneration active"));
    w.softener.status=GMR_SOFT_REGENERATING;
    water_overview_snapshot(&w);
    assert(find_text(page,"Regeneration active"));
    w.state=GMR_WATER_STALE;
    water_overview_snapshot(&w);
    check_action("Regenerate");
    assert(!find_text(page,"62.0%") && !find_text(page,"PP50M20BB"));
    assert(find_text(page,"Leak unknown"));
    water_overview_close_details();
    assert(!find_text(page,LV_SYMBOL_CLOSE));

    static const product_service_port_t services={.submit=record_service,.poll=poll_service};
    w.state=GMR_WATER_LIVE;
    w.softener.status=GMR_SOFT_ONLINE;
    w.softener.enabled=GMR_SOFT_OFF;
    w.softener.regen_pct=0;
    w.valid|=GMR_WATER_TOTAL;
    regen_state=PRODUCT_REGEN_READY;
    /* Match the live content inset and header height, allowing for the
     * preview's own 28 px simulation bar and 4 px gap. */
    lv_obj_set_style_pad_all(page,12,0);
    lv_obj_set_style_pad_top(page,12+HMI_VIEW_HEADER_HEIGHT-32,0);
    lv_obj_set_style_bg_color(page,lv_color_hex(0x10171F),0);
    lv_obj_set_style_bg_opa(page,LV_OPA_COVER,0);
    check_filter_window(display,w,argc==5);
    product_ui_bind_maintenance(&services);
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    assert(check_sensor("Mechanical room","DRY")==check_sensor("Leak group","DRY"));
    lv_obj_t *installed=find_text(page,"Installed");
    assert(installed);
    lv_obj_t *list=lv_obj_get_parent(lv_obj_get_parent(installed));
    check_record(list,0,"Filter 1","Installed","12.10.2026","12:00");
    check_record(list,1,"Filter 2","Installed","12.10.2026","12:00");
    check_record(list,2,"Filter 3","Installed","12.10.2026","12:00");
    if(argc==5)capture(display,"water-logs.bgrx");
    w.group_leak=GMR_WATER_WET;
    sample_log.count=6;
    strcpy(sample_log.rows[0],"2R202612241230");
    strcpy(sample_log.rows[1],"S+202612221530");
    for(unsigned i=3;i<6;i++)strcpy(sample_log.rows[i],"1R202610101010");
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    assert(check_sensor("Mechanical room","DRY")==check_sensor("Leak group","WET"));
    check_record(list,0,"Filter 2","Replaced","24.12.2026","12:30");
    check_record(list,1,"Salt","+20 kg","22.12.2026","15:30");
    check_record(list,3,"Filter 1","Replaced","10.10.2026","10:10");
    assert(lv_obj_get_scroll_bottom(list)>0);
    if(argc==5)capture(display,"service-history.bgrx");
    lv_obj_scroll_to_y(list,80,LV_ANIM_OFF);
    w.group_leak=GMR_WATER_DRY;
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    assert(lv_obj_get_scroll_y(list)==80);
    strcpy(sample_log.rows[0],"1R202612241240");
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    assert(lv_obj_get_scroll_y(list)==0);
    assert(lv_obj_get_y(lv_obj_get_child(list,4))>=lv_obj_get_content_height(list));
    check_record(list,0,"Filter 1","Replaced","24.12.2026","12:40");
    sample_log.count=0;
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    assert(find_text(list,"No service records") && !find_text(list,"Replaced"));
    sample_log.mask=0;
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    assert(find_text(list,"Log unavailable") && !find_text(list,"No service records"));
    sample_log.mask=15;
    sample_log.count=3;
    water_overview_snapshot(&w);
    for(unsigned slot=1;slot<=4;slot++){
        const char *titles[]={"Filter 1","Filter 2","Filter 3","Softener"};
        service_state=PRODUCT_REGEN_READY;
        tap_label(titles[slot-1]);
        lv_obj_t *caption=exact_label(page,slot==4?"Log 20 kg":"Replace filter");
        assert(caption && (slot!=4 || exact_label(page,"Regenerate")));
        if(argc==5 && (slot==1 || slot==4))capture(display,slot==1?"replace.bgrx":"bag.bgrx");
        lv_obj_t *b=lv_obj_get_parent(caption);
        touch(b);
        for(unsigned j=0;j<18;j++){lv_tick_inc(100);touch(b);}
        touch(NULL);
        assert(service_calls==slot-1);
        touch(b);
        for(unsigned j=0;j<24;j++){lv_tick_inc(100);touch(b);}
        touch(NULL);
        assert(service_calls==slot && recorded_slot==slot && regen_count==1);
        assert(find_text(page,"Waiting for HA"));
        service_state=PRODUCT_REGEN_REQUESTED;
        water_overview_poll_valve();
        assert(find_text(page,"Recorded"));
        tap_label(LV_SYMBOL_CLOSE);
    }
    w.state=GMR_WATER_STALE;
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    check_sensor("Mechanical room","UNKNOWN");
    assert(!find_text(page,"Replaced") && find_text(list,"Log unavailable"));
    if(argc==5)capture(display,"water-unknown.bgrx");
    lv_obj_set_style_pad_all(page,0,0);
    tap_label("Softener");
    check_action("Log 20 kg");
    water_overview_close_details();
    product_ui_bind_maintenance(NULL);
    const water_service_t visit={"2026-10-12","Sample maintenance visit"};
    water_overview_render(&(water_display_data_t){.services=&visit,.service_count=1});
    lv_obj_update_layout(page);
    assert(find_text(page,"No sensor data"));
    lv_obj_t *entry=find_text(list,visit.description);
    assert(entry && find_text(lv_obj_get_parent(entry),visit.date));

    hmi_popup_t sheet;
    hmi_popup_create(&sheet,page,NULL,NULL);
    char note[1200];
    memset(note,'A',sizeof note-1);
    note[sizeof note-1]=0;
    hmi_popup_config_t spec={.title="Test",.rows={{.kind=HMI_POPUP_NOTE,.value=note}}};
    hmi_popup_show(&sheet,&spec);
    lv_obj_update_layout(page);
    assert(lv_obj_get_scroll_bottom(sheet.body)>0);
    lv_obj_scroll_to_y(sheet.body,80,LV_ANIM_OFF);
    hmi_popup_show(&sheet,&spec);
    assert(lv_obj_get_scroll_y(sheet.body)==80);
    hmi_popup_close(&sheet);
    hmi_popup_show(&sheet,&spec);
    assert(lv_obj_get_scroll_y(sheet.body)==0);
    return 0;
}
