/* Cabinet host preview. CI uses the synthetic simulator only. */
#include "cabinet_overview.h"
#include "cabinet_details.h"
#include "cabinet_relay.h"
#include "cabinet_control.h"
#include "gmr_cabinet.h"
#include "hmi_view_header.h"
#include "../firmware/components/application/energy/energy_roboto.inc"
#include "product_ui.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t frame[800*480*4];
static lv_display_t *display;
static lv_obj_t *screen;

void product_ui_note_input(void) {}

/* Capture what the real LVGL presenter sends to the GMR owner. */
static gmr_cabinet_view_t published;
static uint16_t preview_on,preview_valid;
bool gmr_cabinet_sample(uint64_t now,gmr_cabinet_output_t *sample)
{
    (void)now;
    memcpy(sample->ids,published.ids,sizeof sample->ids);
    sample->on=preview_on;
    sample->valid=preview_valid;
    return true;
}
bool gmr_cabinet_publish(const gmr_cabinet_view_t *view,uint64_t now)
{
    (void)now;
    published=*view;
    return true;
}

static void check_view(unsigned flags,unsigned selected,unsigned first,unsigned count)
{
    cabinet_overview_sync(flags!=0,lv_tick_get());
    assert(published.flags==flags && published.ids[0]==selected);
    for(unsigned i=1;i<GMR_CABINET_SLOTS;++i)
        assert(published.ids[i]==(i<=count?first+i-1:0));
}

static void flush(lv_display_t *d,const lv_area_t *area,uint8_t *pixels)
{
    (void)area;
    (void)pixels;
    lv_display_flush_ready(d);
}

static lv_obj_t *find(lv_obj_t *o,const char *label,const lv_obj_class_t *type)
{
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return NULL;
    if(lv_obj_check_type(o,type) && (!label || strstr(lv_label_get_text(o),label)))return o;
    for(uint32_t i=0;i<lv_obj_get_child_count(o);i++){
        lv_obj_t *found=find(lv_obj_get_child(o,i),label,type);
        if(found)return found;
    }
    return NULL;
}
static lv_obj_t *text(const char *s){return find(screen,s,&lv_label_class);}

static void tap(int x,int y)
{
    lv_obj_update_layout(screen);
    lv_point_t pt={x,y};
    lv_obj_t *hit=lv_indev_search_obj(screen,&pt);
    assert(hit);
    lv_obj_send_event(hit,LV_EVENT_CLICKED,NULL);
    lv_obj_update_layout(screen);
}

static void search(const char *s)
{
    lv_obj_t *q=find(screen,NULL,&lv_textarea_class);
    assert(q);
    lv_textarea_set_text(q,s);
    lv_obj_update_layout(screen);
}

static void capture(const char *name)
{
    lv_refr_now(display);
    FILE *f=fopen(name,"wb");
    assert(f && fwrite(frame,1,sizeof frame,f)==sizeof frame);
    fclose(f);
}

/* Use the LVGL pointer path for drag, hold, and release ordering. */
static lv_indev_t *pointer;
static lv_indev_data_t sample;
static void read_sample(lv_indev_t *dev,lv_indev_data_t *out)
{
    (void)dev;
    out->point=sample.point;
    out->state=sample.state;
}

static void stroke(int x,int y,int dx,int dy,int ms)
{
    if(!pointer){
        pointer=lv_indev_create();
        lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
        lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
        lv_indev_set_read_cb(pointer,read_sample);
    }
    lv_obj_update_layout(screen);
    int steps=ms/20;
    for(int i=0;i<=steps;i++){
        sample.point=(lv_point_t){x+i*dx/steps,y+i*dy/steps};
        sample.state=LV_INDEV_STATE_PRESSED;
        lv_tick_inc(20);
        lv_indev_read(pointer);
    }
    sample.state=LV_INDEV_STATE_RELEASED;
    lv_indev_read(pointer);
    for(int i=0;i<60;i++){lv_tick_inc(16);lv_timer_handler();}
    lv_obj_update_layout(screen);
}

static void setup(void)
{
    lv_init();
    display=lv_display_create(800,480);
    lv_display_set_buffers(display,frame,NULL,sizeof frame,LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display,flush);
    screen=lv_screen_active();
    lv_obj_remove_style_all(screen);
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);
    const char *names[]={"Energy","Water","Cabinet","Diagnostics"};
    const hmi_page_badge_t icons[]={HMI_BADGE_ENERGY,HMI_BADGE_WATER,HMI_BADGE_CABINET,HMI_BADGE_DIAGNOSTICS};
    const uint32_t colors[]={0xEDC35B,0x49BDE9,0xA6A0FA,0xEDAA53};
    hmi_view_header_actions_t header={.page_names=names,.page_icons=icons,.page_colors=colors};
    lv_label_set_text(hmi_view_header_create(screen,"Cabinet",2,4,&header),"MANUAL");
    lv_obj_t *content=lv_obj_create(screen);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content,800,437);
    lv_obj_set_flex_flow(content,LV_FLEX_FLOW_COLUMN);
    cabinet_overview_create(content);
    lv_refr_now(display);
}

/* Exercise the actual popup with a local callback port. Nothing here links
 * to a transport. The ordinary synthetic overview remains read-only. */
static cab_relay_state_t relay;
static bool watching,accept,target;
static unsigned sends,polls;
static uint32_t expire;
static void watch_relay(const char *id,const char *address)
{
    if(!id){assert(watching && !address);watching=false;return;}
    assert(!watching && !strcmp(id,"R71") && !strcmp(address,"S9/O21"));
    watching=true;
}
static cab_relay_state_t read_relay(const char *id,const char *address)
{
    assert(watching && !strcmp(id,"R71") && !strcmp(address,"S9/O21"));
    polls++;
    if(expire && lv_tick_get()>=expire)relay.known=false;
    return relay;
}
static bool send_relay(const char *id,const char *address,bool on,uint32_t session)
{
    assert(session==relay.session);
    assert(watching && !strcmp(id,"R71") && !strcmp(address,"S9/O21"));
    sends++;
    target=on;
    if(accept)relay.status=CAB_RELAY_PENDING;
    return accept;
}
static void advance(void)
{
    lv_tick_inc(300);
    lv_timer_handler();
    lv_obj_update_layout(screen);
}
static lv_point_t center(lv_obj_t *button)
{
    lv_area_t box;
    lv_obj_update_layout(screen);
    lv_obj_get_coords(button,&box);
    return (lv_point_t){(box.x1+box.x2)/2,(box.y1+box.y2)/2};
}
static void check_board_led(const cab_catalog_t *cat,hmi_popup_t *popup)
{
    lv_obj_t *graph=lv_obj_create(screen);
    lv_obj_remove_style_all(graph);
    lv_obj_add_flag(graph,LV_OBJ_FLAG_FLOATING);
    lv_obj_set_size(graph,780,134);
    const cab_display_data_t data={0};
    cabinet_power_draw(graph,popup,cat,&data,cat->rows,(cab_scope_t){0},NULL);
    cabinet_power_indicate(71,CAB_ON);
    lv_obj_update_layout(screen);
    lv_obj_t *label=find(graph,"O21",&lv_label_class);
    lv_obj_t *led=NULL;
    for(uint32_t i=0;i<lv_obj_get_child_count(graph);i++){
        lv_obj_t *o=lv_obj_get_child(graph,i);
        if(lv_color_eq(lv_obj_get_style_bg_color(o,0),lv_color_hex(0xff403b)))led=o;
    }
    assert(label && led);
    lv_area_t text_box,led_box;
    lv_obj_get_coords(label,&text_box);
    lv_obj_get_coords(led,&led_box);
    /* Keep the complete lens alongside the output, inside the label's vertical span. */
    assert(led_box.y1>=text_box.y1 && led_box.y2<=text_box.y2);
    assert(led_box.x1>text_box.x2 && led_box.x1-text_box.x2<=8);
    cabinet_power_indicate(71,CAB_OFF);
    assert(lv_color_eq(lv_obj_get_style_bg_color(led,0),lv_color_hex(0x101a22)));
    cabinet_power_clear();
    lv_obj_delete(graph);
}

/* Keep the pointer down across actual 200 ms popup polls. A timer may
 * refresh a button, but only a new pointer sample may complete a hold. */
static void check_hold_gap(hmi_popup_t *popup,const cab_catalog_t *cat,const cab_record_t *lamp)
{
    enum { RENEW, RENEW_OFF, RELEASE, LOST, CHANGED, TIMEOUT, DENIED, DRAG, STALL, REJOIN, LATE_REJOIN, CLOSE };
    for(unsigned scenario=RENEW;scenario<=CLOSE;scenario++){
        const unsigned before=sends;
        const bool initial=scenario==RELEASE || scenario==RENEW_OFF;
        const bool success=scenario==RENEW || scenario==RENEW_OFF;
        relay=(cab_relay_state_t){.status=CAB_RELAY_READY,.known=true,.on=initial,
                                  .allow_on=!initial,.allow_off=initial};
        relay.session=21;
        cabinet_record_details(popup,cat,lamp,CI_RELAY,NULL,false);
        const unsigned button=initial?1:0;
        const lv_point_t at=center(popup->commands[button].button);
        sample.point=at;
        sample.state=LV_INDEV_STATE_PRESSED;
        for(unsigned t=0;t<=3800;t+=20){
            const bool gap=(t>=700 && t<1500) ||
                           (t>=1840 && t<(scenario==TIMEOUT?3700u:2500u));
            relay.status=gap?CAB_RELAY_REFRESHING:CAB_RELAY_READY;
            relay.allow_on=!gap && !initial;
            relay.allow_off=!gap && initial;
            if(t>=1000 && t<1460){
                if(scenario==LOST)relay.status=CAB_RELAY_OFFLINE;
                if(scenario==DENIED)relay.status=CAB_RELAY_DISABLED;
                if(scenario==CHANGED)relay.on=true;
            }else relay.on=initial;
            /* Same label, bit and action after a source restart. A hold must
             * also stop when the new session first appears at the deadline. */
            if((scenario==REJOIN && t==1200) || (scenario==LATE_REJOIN && t==2500))relay.session++;
            if(scenario==RELEASE && t>=2220)sample.state=LV_INDEV_STATE_RELEASED;
            if(scenario==DRAG && t>=2220)sample.point.x=at.x-200;
            if(scenario==CLOSE && t==2220)hmi_popup_close(popup);
            /* LVGL resumes its input timer on every press even in event
             * mode. Deliver samples manually to isolate the popup timer. */
            lv_timer_pause(lv_indev_get_read_timer(pointer));
            lv_tick_inc(20);
            lv_timer_handler();
            if(t==1200 && scenario==RENEW){
                assert(popup->commands[button].holding && !text("Read only"));
                assert(!cab_relay_can_set(relay,true));
            }
            if(t==2500)assert(sends==before);
            if(scenario==STALL && t>=2220 && t<2740)continue;
            lv_indev_read(pointer);
            if(t==2140 && success){
                assert(text("Keep holding...") && !text("Hold for 2 seconds"));
                assert(lv_obj_get_width(popup->commands[button].progress)==
                       lv_obj_get_width(popup->commands[button].button));
            }
            if(sends>before)assert(success && t>=2500 && target!=initial);
        }
        sample.state=LV_INDEV_STATE_RELEASED;
        lv_indev_read(pointer);
        advance();
        assert(sends==before+success && !popup->commands[button].holding);
        assert(lv_obj_has_flag(popup->hold_hint,LV_OBJ_FLAG_HIDDEN));
        hmi_popup_close(popup);
    }
}

static void check_relay(void)
{
    static const cab_relay_port_t port={watch_relay,read_relay,send_relay};
    static const cab_record_t lamp={.id="R71",.relay="R71",.address="S9/O21",.name="Desk lamp",.source="Example"};
    static const cab_catalog_t cat={.rows=&lamp,.count=1};
    hmi_popup_t popup;
    hmi_popup_create(&popup,screen,NULL,NULL);
    check_board_led(&cat,&popup);
    cabinet_bind_relays(&port);
    relay=(cab_relay_state_t){.status=CAB_RELAY_READY,.known=true,.allow_off=true,.allow_on=true};
    cabinet_record_details(&popup,&cat,&lamp,CI_OUTPUT,NULL,false);
    assert(!watching);
    hmi_popup_close(&popup);
    cabinet_record_details(&popup,&cat,&lamp,CI_RELAY,NULL,true);
    assert(!watching);
    hmi_popup_close(&popup);
    cabinet_record_details(&popup,&cat,&lamp,CI_RELAY,NULL,false);
    assert(watching && popup.commands[0].press && !popup.commands[1].press);
    lv_point_t on=center(popup.commands[0].button),off=center(popup.commands[1].button);
    stroke(on.x,on.y,0,0,140);
    stroke(on.x,on.y,0,0,1850);
    /* A partial hold cannot survive dismissal and re-opening on the
     * same physical button, even if the pointer has not lifted. */
    sample.point=on;
    sample.state=LV_INDEV_STATE_PRESSED;
    for(int i=0;i<60;i++){lv_tick_inc(20);lv_indev_read(pointer);}
    assert(popup.commands[0].holding);
    hmi_popup_close(&popup);
    assert(!watching && !popup.commands[0].holding);
    cabinet_record_details(&popup,&cat,&lamp,CI_RELAY,NULL,false);
    for(int i=0;i<60;i++){lv_tick_inc(20);lv_indev_read(pointer);}
    sample.state=LV_INDEV_STATE_RELEASED;
    lv_indev_read(pointer);
    assert(!sends && !popup.commands[0].holding);
    stroke(on.x,on.y,-210,0,2400);
    stroke(off.x,off.y,0,0,2250);
    assert(!sends);
    expire=lv_tick_get()+1400;
    stroke(on.x,on.y,0,0,2400);
    assert(!sends && !popup.commands[0].press);
    relay.cached=true;
    expire=0;
    advance();
    assert(text("Last reported OFF") && popup.commands[0].press && !popup.commands[1].press);
    relay.allow_on=false;
    advance();
    assert(!popup.commands[0].press);
    relay.allow_on=true;
    advance();
    accept=true;
    stroke(on.x,on.y,0,0,4600);
    assert(sends==1 && target && !popup.commands[0].press && !popup.commands[1].press);
    relay.status=CAB_RELAY_REJECTED;
    advance();
    assert(text("Rejected") && !popup.commands[0].press);
    relay.status=CAB_RELAY_READY;
    relay.known=true;
    relay.cached=false;
    advance();
    stroke(on.x,on.y,0,0,2250);
    assert(sends==2 && target);
    relay.status=CAB_RELAY_ACCEPTED;
    advance();
    assert(text("Accepted - checking ON") && !text("Confirmed"));
    assert(text("Output OFF") && !popup.commands[0].press && !popup.commands[1].press);
    relay.status=CAB_RELAY_OBSERVED;
    relay.known=false;
    relay.cached=true;
    relay.on=true;
    advance();
    assert(text("Last reported ON") && !popup.commands[1].press && !text("Confirmed"));
    relay.cached=false;
    relay.known=true;
    advance();
    assert(text("Output ON") && !popup.commands[0].press && popup.commands[1].press);
    accept=false;
    stroke(off.x,off.y,0,0,2250);
    assert(sends==3 && !target && text("Not sent"));
    hmi_popup_close(&popup);
    assert(!watching);
    unsigned before=polls;
    advance();
    assert(polls==before);
    relay.status=CAB_RELAY_DISABLED;
    cabinet_record_details(&popup,&cat,&lamp,CI_RELAY,NULL,false);
    assert(text("Output ON") && text("Read only"));
    assert(!popup.commands[0].press && !popup.commands[1].press);
    hmi_popup_close(&popup);
    relay.status=CAB_RELAY_PROTECTED;
    cabinet_record_details(&popup,&cat,&lamp,CI_RELAY,NULL,false);
    assert(text("Use Water controls") && !popup.commands[0].press && !popup.commands[1].press);
    hmi_popup_close(&popup);
    assert(!watching);
    relay.status=CAB_RELAY_READY;
    cabinet_record_details(&popup,&cat,&lamp,CI_RELAY,NULL,false);
    accept=true;
    stroke(off.x,off.y,0,0,2250);
    assert(sends==4 && !target);
    lv_tick_inc(16000);
    advance();
    advance();
    assert(text("Unconfirmed") && !popup.commands[0].press && !popup.commands[1].press);
    hmi_popup_close(&popup);
    check_hold_gap(&popup,&cat,&lamp);
    cabinet_record_details(&popup,&cat,&lamp,CI_RELAY,NULL,false);
    assert(watching);
    lv_obj_delete(popup.overlay);
    assert(!watching);
    cabinet_bind_relays(NULL);
}

int main(int argc,char **argv)
{
    setup();
    for(int i=1;i<argc;i++){
        int x,y,dx,dy;
        unsigned flags,selected,first,count;
        if(!strcmp(argv[i],"test-relay"))check_relay();
        else if(sscanf(argv[i],"view=%u,%u,%u,%u",&flags,&selected,&first,&count)==4)
            check_view(flags,selected,first,count);
        else if(sscanf(argv[i],"led=%u,%u",&flags,&selected)==2){
            preview_on=(uint16_t)flags;
            preview_valid=(uint16_t)selected;
            cabinet_overview_sync(true,lv_tick_get());
        }
        else if(!strncmp(argv[i],"query=",6))search(argv[i]+6);
        else if(!strncmp(argv[i],"expect=",7)){
            if(!text(argv[i]+7)){
                fprintf(stderr,"Missing Cabinet label at step %d: %s\n",i,argv[i]+7);
                return 1;
            }
        }
        else if(sscanf(argv[i],"drag=%d,%d,%d,%d",&x,&y,&dx,&dy)==4)stroke(x,y,dx,dy,120);
        else if(sscanf(argv[i],"hold=%d,%d",&x,&y)==2)stroke(x,y,0,0,1100);
        else if(sscanf(argv[i],"touch=%d,%d",&x,&y)==2)stroke(x,y,0,0,60);
        else if(sscanf(argv[i],"tap=%d,%d",&x,&y)==2)tap(x,y);
        else if(!strcmp(argv[i],"close"))cabinet_overview_close_details();
        else capture(argv[i]);
    }
    return 0;
}
