#include "connection_view.h"
#include "settings_widgets.h"
#include "product_ui.h"
#include "hmi_split_keyboard.h"
#include "hmi_live_editor.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *back_screen;
static bool communication_open, editing_enabled;
static lv_obj_t *communication_screen,*communication_form;
static hmi_split_keyboard_t communication_keyboard;
enum { COMMUNICATION_TAB_COUNT=3, SENSOR_SECTION=COMMUNICATION_TAB_COUNT };
static lv_obj_t *communication_title,*communication_tab_bar;
static lv_obj_t *communication_status,*communication_apply[3],*communication_ticks[2];
static lv_obj_t *communication_fields[HMI_LIVE_FIELD_COUNT],*wifi_scan_button,*wifi_results;
static lv_obj_t *mqtt_port,*mqtt_tls;
static lv_obj_t *source_switch,*source_note,*source_apply,*rtu_slave,*rtu_baud,*rtu_parity;
static lv_obj_t *rtu_options,*rtu_energy,*rtu_test;
static hmi_live_link_t link_saved;
static hmi_live_config_status_t link_state;
static lv_timer_t *wifi_scan_timer;
static lv_timer_t *import_timer;
static uint32_t import_started;
static bool import_ready;
static lv_obj_t *import_panel,*import_preview,*import_apply;
/* The driver shares one in-flight scan. Drain it on timeout or Back without
 * delivering its results to a newly opened session. */
static bool scan_belongs_to_view;
static bool communication_dirty[2],communication_restart;
static lv_obj_t *communication_sections[SENSOR_SECTION+1],*communication_tabs[COMMUNICATION_TAB_COUNT];
static unsigned communication_section;
static char wifi_networks[16][33];
static const char *const communication_labels[HMI_LIVE_FIELD_COUNT]={
    "Wi-Fi SSID","Wi-Fi password","Broker address","MQTT username","MQTT password",
    "MQTT client ID","Source timeout (ms)","Energy topic"
};
static const char *const communication_hints[HMI_LIVE_FIELD_COUNT]={
    [HMI_LIVE_WIFI_SSID]="Network the panel joins at startup.",
    [HMI_LIVE_WIFI_PASS]="Network password, at least 8 characters.",
    [HMI_LIVE_MQTT_URI]="Broker IP address or hostname, without the port.",
    [HMI_LIVE_MQTT_USER]="Account name, if the broker requires one.",
    [HMI_LIVE_MQTT_PASS]="Password for this MQTT account.",
    [HMI_LIVE_MQTT_CID]="Optional unique name for this panel on the broker.",
    [HMI_LIVE_HEARTBEAT_MS]="Time until offline after the last update (1000 - 600000 ms).",
    [HMI_LIVE_TOPIC_ENERGY]="MQTT topic carrying the Energy JSON updates."
};
static bool is_secret_field(unsigned i)
{
    return i==HMI_LIVE_WIFI_PASS||i==HMI_LIVE_MQTT_PASS;
}
static void hide_communication_keyboard(void)
{
    hmi_split_keyboard_hide(&communication_keyboard);
}
static void communication_focus(lv_event_t *event)
{
    lv_obj_t *field=lv_event_get_target(event);
    hmi_split_keyboard_show(&communication_keyboard,field);
    lv_obj_update_layout(communication_screen);
    lv_obj_scroll_to_view_recursive(field,LV_ANIM_OFF);
    product_ui_note_input();
}
static void clear_communication_fields(void)
{
    hide_communication_keyboard();
    lv_textarea_set_text(mqtt_port,"1883");
    lv_obj_remove_state(mqtt_tls,LV_STATE_CHECKED);
    for(unsigned i=0;i<HMI_LIVE_FIELD_COUNT;i++)
        lv_textarea_set_text(communication_fields[i],"");
}
static void set_source_editable(bool enabled)
{
    lv_obj_t *controls[]={source_switch,rtu_energy,rtu_slave,rtu_baud,rtu_parity};
    for(unsigned i=0;i<sizeof controls/sizeof controls[0];i++){
        if(enabled)lv_obj_remove_state(controls[i],LV_STATE_DISABLED);
        else lv_obj_add_state(controls[i],LV_STATE_DISABLED);
    }
}
static void disable_communication_fields(void)
{
    editing_enabled=false;
    lv_obj_add_state(mqtt_port,LV_STATE_DISABLED);
    lv_obj_add_state(mqtt_tls,LV_STATE_DISABLED);
    lv_obj_add_state(source_apply,LV_STATE_DISABLED);
    set_source_editable(false);
    for(unsigned i=0;i<3;i++)lv_obj_add_state(communication_apply[i],LV_STATE_DISABLED);
    lv_obj_add_state(wifi_scan_button,LV_STATE_DISABLED);
    for(unsigned i=0;i<HMI_LIVE_FIELD_COUNT;i++)
        lv_obj_add_state(communication_fields[i],LV_STATE_DISABLED);
}
void connection_view_dismiss(void)
{
    if(!communication_open)return;
    lv_dropdown_close(rtu_energy);
    lv_dropdown_close(rtu_baud);
    lv_dropdown_close(rtu_parity);
    scan_belongs_to_view=false;
    if(import_timer)lv_timer_delete(import_timer);
    import_timer=NULL;
    import_ready=false;
    hmi_import_stop();
    lv_label_set_text(import_preview,"");
    lv_obj_add_flag(import_panel,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(import_apply,LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(communication_form,LV_OBJ_FLAG_HIDDEN);
    hmi_live_editor_cancel();
    clear_communication_fields();
    communication_open=false;
}
static void close_communication(lv_event_t *event)
{
    (void)event;
    connection_view_dismiss();
    product_ui_note_input();
    lv_screen_load(back_screen);
}
static void update_communication_ticks(void)
{
    for(unsigned i=0;i<2;i++)
        lv_label_set_text(communication_ticks[i],!communication_dirty[i]&&hmi_live_editor_saved(i==0)?LV_SYMBOL_OK:"");
}

static void communication_changed(lv_event_t *event)
{
    const unsigned field=(unsigned)(uintptr_t)lv_event_get_user_data(event);
    if(field>=HMI_LIVE_HEARTBEAT_MS)return;
    const unsigned section=field<HMI_LIVE_MQTT_URI?0:1;
    communication_dirty[section]=true;
    update_communication_ticks();
}

static void apply_communication(lv_event_t *event)
{
    const hmi_live_edit_group_t group=(hmi_live_edit_group_t)(uintptr_t)lv_event_get_user_data(event);
    const bool wifi=group==HMI_LIVE_EDIT_WIFI;
    const bool sensors=group==HMI_LIVE_EDIT_SENSORS;
    product_ui_note_input();
    hide_communication_keyboard();
    const unsigned start=wifi?HMI_LIVE_WIFI_SSID:sensors?HMI_LIVE_HEARTBEAT_MS:HMI_LIVE_MQTT_URI;
    const unsigned end=wifi?HMI_LIVE_MQTT_URI:sensors?HMI_LIVE_FIELD_COUNT:HMI_LIVE_HEARTBEAT_MS;
    for(unsigned i=start;i<end;i++){
        const char *value=lv_textarea_get_text(communication_fields[i]);
        char uri[sizeof(((hmi_live_config_t *)0)->mqtt_uri)];
        if(i==HMI_LIVE_MQTT_URI){
            const char *port=lv_textarea_get_text(mqtt_port);
            if(!hmi_live_broker_port_valid(port)){
                lv_label_set_text(communication_status,"Port must be between 1 and 65535.");
                return;
            }
            if(!hmi_live_broker_uri_build(uri,sizeof uri,value,port,lv_obj_has_state(mqtt_tls,LV_STATE_CHECKED))){
                lv_label_set_text(communication_status,"Enter a valid broker IP address or hostname.");
                return;
            }
            value=uri;
        }
        if(!hmi_live_editor_set((hmi_live_field_t)i,value)){
            lv_label_set_text_fmt(communication_status,"Invalid field: %s",communication_labels[i]);
            return;
        }
    }
    switch(hmi_live_editor_apply_group(group)){
    case HMI_LIVE_EDIT_SAVED: {
        if(!sensors){
            const hmi_live_field_t password=wifi?HMI_LIVE_WIFI_PASS:HMI_LIVE_MQTT_PASS;
            lv_textarea_set_text(communication_fields[password],"");
            lv_textarea_set_placeholder_text(communication_fields[password],
                hmi_live_editor_has_secret(password)?"Stored - blank keeps password":"Enter password");
            communication_dirty[group]=false;
        }
        communication_restart=true;
        update_communication_ticks();
        const bool complete=hmi_live_editor_saved(true)&&hmi_live_editor_saved(false);
        lv_label_set_text(communication_status,complete?"Saved. Restart HMI to activate.":
                          sensors?"Sensors saved. Complete connection settings to activate.":
                          wifi?"Wi-Fi saved. Set up MQTT next.":"MQTT saved. Set up Wi-Fi next.");
        break;
    }
    case HMI_LIVE_EDIT_INVALID:
        lv_label_set_text(communication_status,sensors?
            "Timeout 1000-600000 ms; topic without spaces, # or +.":
            "Invalid or missing fields in this section.");
        break;
    case HMI_LIVE_EDIT_RETRY:
        lv_label_set_text(communication_status,"Save failed; previous settings verified. Retry.");
        break;
    default:
        clear_communication_fields();
        disable_communication_fields();
        update_communication_ticks();
        lv_label_set_text(communication_status,"Storage recovery required; no activation.");
        break;
    }
}

static void select_wifi_network(lv_event_t *event)
{
    const char *ssid=lv_event_get_user_data(event);
    lv_obj_t *field=communication_fields[HMI_LIVE_WIFI_SSID];
    if(strcmp(lv_textarea_get_text(field),ssid)){
        lv_textarea_set_text(field,ssid);
        lv_textarea_set_text(communication_fields[HMI_LIVE_WIFI_PASS],"");
        lv_textarea_set_placeholder_text(communication_fields[HMI_LIVE_WIFI_PASS],"Enter password");
    }
    lv_obj_add_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    product_ui_note_input();
}

static void poll_wifi_scan(lv_timer_t *timer)
{
    const int count=hmi_live_editor_scan(false,wifi_networks,sizeof wifi_networks/sizeof wifi_networks[0]);
    if(count==-2)return;
    lv_timer_delete(timer);
    wifi_scan_timer=NULL;
    if(!communication_open || !editing_enabled)return;
    lv_obj_remove_state(wifi_scan_button,LV_STATE_DISABLED);
    if(!scan_belongs_to_view || communication_section!=HMI_TEST_WIFI)return;
    if(count<=0){
        lv_label_set_text(communication_status,count<0?"Wi-Fi scan failed. Retry.":"No Wi-Fi networks found.");
        return;
    }
    for(int i=0;i<count;i++){
        lv_obj_t *button=action_button(wifi_results,wifi_networks[i],320,select_wifi_network,wifi_networks[i]);
        lv_obj_set_width(button,lv_pct(100));
    }
    lv_obj_remove_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(communication_status,"Select a network or enter an SSID manually.");
}

static void start_wifi_scan(lv_event_t *event)
{
    (void)event;
    if(wifi_scan_timer)return;
    product_ui_note_input();
    hide_communication_keyboard();
    lv_obj_clean(wifi_results);
    lv_obj_add_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    if(hmi_live_editor_scan(true,NULL,0)!=-2){
        lv_label_set_text(communication_status,"Wi-Fi scan unavailable. Retry.");
        return;
    }
    wifi_scan_timer=lv_timer_create(poll_wifi_scan,200,NULL);
    if(wifi_scan_timer){
        scan_belongs_to_view=true;
        lv_obj_add_state(wifi_scan_button,LV_STATE_DISABLED);
        lv_label_set_text(communication_status,"Scanning Wi-Fi...");
    }
}

static void show_communication_section(unsigned section)
{
    communication_section=section;
    hide_communication_keyboard();
    for(unsigned i=0;i<=SENSOR_SECTION;i++){
        if(i==section){
            lv_obj_remove_flag(communication_sections[i],LV_OBJ_FLAG_HIDDEN);
            if(i<COMMUNICATION_TAB_COUNT)lv_obj_add_state(communication_tabs[i],LV_STATE_CHECKED);
        }else{
            lv_obj_add_flag(communication_sections[i],LV_OBJ_FLAG_HIDDEN);
            if(i<COMMUNICATION_TAB_COUNT)lv_obj_remove_state(communication_tabs[i],LV_STATE_CHECKED);
        }
    }
    lv_label_set_text(communication_status,"");
    lv_obj_scroll_to_y(communication_form,0,LV_ANIM_OFF);
}

static void switch_communication_section(lv_event_t *event)
{
    product_ui_note_input();
    show_communication_section((unsigned)(uintptr_t)lv_event_get_user_data(event));
}

static void test_communication(lv_event_t *event)
{
    const hmi_live_test_t connection=(hmi_live_test_t)(uintptr_t)lv_event_get_user_data(event);
    product_ui_note_input();
    hide_communication_keyboard();
    if(connection==HMI_TEST_MODBUS && communication_restart){
        lv_label_set_text(communication_status,"Restart HMI to test the saved source.");
        return;
    }
    if(connection!=HMI_TEST_MODBUS){
        if(communication_dirty[connection]){
            lv_label_set_text(communication_status,"Apply your changes before testing.");
            return;
        }
        if(!hmi_live_editor_saved(true)||!hmi_live_editor_saved(false)){
            lv_label_set_text(communication_status,"Test checks the active connection. Save both sections to commission.");
            return;
        }
        if(communication_restart){
            lv_label_set_text(communication_status,"Restart HMI to test the saved settings.");
            return;
        }
    }
    const hmi_live_test_result_t result=hmi_live_editor_test(connection);
    lv_label_set_text(communication_status,result==HMI_TEST_UNAVAILABLE?
        "This connection is not active.":
        connection==HMI_TEST_MODBUS?
            (result==HMI_TEST_CONNECTED?"Modbus Energy heartbeat received.":"No fresh Modbus Energy heartbeat."):
        connection==HMI_TEST_WIFI?
            (result==HMI_TEST_CONNECTED?"Wi-Fi connected with an IP address.":"Wi-Fi is not connected with an IP address."):
            (result==HMI_TEST_CONNECTED?"MQTT broker connected.":"MQTT broker is not connected."));
}

static void apply_import(lv_event_t *event)
{
    (void)event;
    product_ui_note_input();
    if(!communication_open || !import_ready)return;
    hmi_live_edit_result_t result=hmi_live_editor_apply();
    if(result==HMI_LIVE_EDIT_RETRY){
        lv_label_set_text(communication_status,"Previous settings verified. Retry Apply or cancel.");
        return;
    }
    import_ready=false;
    lv_obj_add_flag(import_apply,LV_OBJ_FLAG_HIDDEN);
    if(result==HMI_LIVE_EDIT_SAVED){
        communication_restart=true;
        lv_label_set_text(communication_status,"Saved. Restart HMI to activate.");
    }else{
        lv_label_set_text(communication_status,"Could not verify settings. Check storage before restarting.");
    }
}

static void poll_import(lv_timer_t *timer)
{
    hmi_import_result_t result=hmi_import_poll(lv_tick_elaps(import_started));
    if(result==HMI_IMPORT_WAIT)return;
    lv_timer_delete(timer);
    import_timer=NULL;
    if(result!=HMI_IMPORT_READY){
        lv_label_set_text(communication_status,result==HMI_IMPORT_TIMEOUT?
            "USB import timed out. Cancel and try again.":"Invalid USB data. Cancel and try again.");
        return;
    }
    import_ready=true;
    const char *topic=hmi_live_editor_text(HMI_LIVE_TOPIC_ENERGY);
    lv_label_set_text_fmt(import_preview,
        "Wi-Fi: %s\nBroker: %s\nUser: %s\nClient ID: %s\nTimeout: %s ms\nEnergy: %s",
        hmi_live_editor_text(HMI_LIVE_WIFI_SSID),hmi_live_editor_text(HMI_LIVE_MQTT_URI),
        hmi_live_editor_text(HMI_LIVE_MQTT_USER),hmi_live_editor_text(HMI_LIVE_MQTT_CID),
        hmi_live_editor_text(HMI_LIVE_HEARTBEAT_MS),*topic?topic:"(unset)");
    lv_label_set_text(communication_status,"Review before replacing all connection settings, including passwords.");
    lv_obj_remove_flag(import_apply,LV_OBJ_FLAG_HIDDEN);
}

static void start_import(lv_event_t *event)
{
    (void)event;
    if(!editing_enabled || import_timer || import_ready)return;
    product_ui_note_input();
    hide_communication_keyboard();
    scan_belongs_to_view=false;
    if(!hmi_import_start()){
        lv_label_set_text(communication_status,"USB import unavailable.");
        return;
    }
    import_started=lv_tick_get();
    import_timer=lv_timer_create(poll_import,25,NULL);
    if(!import_timer){
        hmi_import_stop();
        lv_label_set_text(communication_status,"Cannot start USB import.");
        return;
    }
    lv_obj_add_flag(communication_form,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(communication_tab_bar,LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(import_panel,LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(communication_status,"Send one USB configuration within 30 seconds. Cancel to discard.");
}

static void source_changed(lv_event_t *event)
{
    if(event){
        product_ui_note_input();
        hide_communication_keyboard();
    }
    const bool rtu=lv_obj_has_state(source_switch,LV_STATE_CHECKED);
    const bool ready=hmi_live_editor_rtu_available();
    set_source_editable(link_state!=HMI_LIVE_CONFIG_FAILED);
    if(rtu){
        lv_obj_remove_flag(rtu_options,LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(rtu_test,LV_OBJ_FLAG_HIDDEN);
    }else{
        lv_obj_add_flag(rtu_options,LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(rtu_test,LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(source_note,link_state==HMI_LIVE_CONFIG_FAILED?"Cannot read the saved source.":
        !rtu?"Off selects MQTT over Wi-Fi. On selects RS485.":
        !ready?"RS485 pins are unavailable in this build. Turn off for MQTT.":
        "Receive data via RS485. Wi-Fi and MQTT stay off after restart.");
    if(link_state==HMI_LIVE_CONFIG_FAILED || (rtu&&!ready))lv_obj_add_state(source_apply,LV_STATE_DISABLED);
    else lv_obj_remove_state(source_apply,LV_STATE_DISABLED);
}

static void apply_source(lv_event_t *event)
{
    (void)event;
    product_ui_note_input();
    hide_communication_keyboard();
    if(!communication_open || !editing_enabled || link_state==HMI_LIVE_CONFIG_FAILED)return;
    hmi_live_link_t next=link_saved;
    next.rtu=lv_obj_has_state(source_switch,LV_STATE_CHECKED);
    if(next.rtu){
        if(!hmi_live_editor_rtu_available())return;
        const char *p=lv_textarea_get_text(rtu_slave);
        unsigned id=0;
        while(*p>='0'&&*p<='9')id=id*10u+(unsigned)(*p++-'0');
        if(*p || !id || id>247){
            lv_label_set_text(communication_status,"Enter a Modbus address from 1 to 247.");
            return;
        }
        next.slave=(uint8_t)id;
        next.baud=(uint8_t)lv_dropdown_get_selected(rtu_baud);
        next.parity=(uint8_t)lv_dropdown_get_selected(rtu_parity);
        next.energy_version=(uint8_t)(1+lv_dropdown_get_selected(rtu_energy));
    }
    const hmi_record_outcome_t result=hmi_live_editor_apply_link(
        link_state==HMI_LIVE_CONFIG_LOADED?&link_saved:NULL,&next);
    if(result==HMI_RECORD_NEW){
        link_saved=next;
        link_state=HMI_LIVE_CONFIG_LOADED;
        communication_restart=true;
        lv_label_set_text(communication_status,next.rtu?"Modbus RTU saved. Restart to switch.":"MQTT saved. Restart to switch.");
    }else if(result==HMI_RECORD_OLD)lv_label_set_text(communication_status,"Source unchanged. Retry Apply or cancel.");
    else{
        link_state=HMI_LIVE_CONFIG_FAILED;
        source_changed(NULL);
        lv_label_set_text(communication_status,"Source could not be verified. Reopen settings.");
    }
}

static lv_obj_t *field_row(lv_obj_t *section)
{
    lv_obj_t *row=settings_row(section);
    lv_obj_set_style_pad_ver(row,3,0);
    return row;
}

static lv_obj_t *field_group(lv_obj_t *parent)
{
    lv_obj_t *group=container(parent,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(group,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(group,0,0);
    lv_obj_set_style_pad_gap(group,4,0);
    return group;
}

static lv_obj_t *text_field(lv_obj_t *row,int32_t width)
{
    lv_obj_t *field=lv_textarea_create(row);
    lv_textarea_set_one_line(field,true);
    lv_obj_set_size(field,width,42);
    lv_obj_set_style_bg_color(field,lv_color_hex(HEADER),0);
    lv_obj_set_style_border_color(field,lv_color_hex(BORDER),0);
    lv_obj_set_style_border_color(field,lv_color_hex(HOUSE),LV_STATE_FOCUSED);
    lv_obj_set_style_text_color(field,lv_color_hex(TEXT),0);
    lv_obj_set_style_text_color(field,lv_color_hex(MUTED),LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_font(field,&lv_font_montserrat_16,0);
    lv_obj_set_style_pad_ver(field,9,0);
    lv_obj_add_event_cb(field,communication_focus,LV_EVENT_CLICKED,NULL);
    return field;
}

static void create_link_settings(lv_obj_t *section)
{
    lv_obj_t *row=field_row(section);
    source_note=settings_caption(row,"Use Modbus RTU","",false);
    source_switch=lv_switch_create(row);
    lv_obj_set_size(source_switch,78,40);
    lv_obj_add_event_cb(source_switch,source_changed,LV_EVENT_VALUE_CHANGED,NULL);
    rtu_options=field_group(section);
    row=field_row(rtu_options);
    settings_caption(row,"Energy format","Match the register layout sent by the controller.",false);
    rtu_energy=settings_dropdown(row,"v1 - 30 words\nv2 - 122 words",260);
    row=field_row(rtu_options);
    settings_caption(row,"Address","Modbus device ID of this panel (1 - 247).",false);
    rtu_slave=text_field(row,260);
    lv_textarea_set_accepted_chars(rtu_slave,"0123456789");
    lv_textarea_set_max_length(rtu_slave,3);
    row=field_row(rtu_options);
    settings_caption(row,"Baud","Use the same serial speed as the controller.",false);
    rtu_baud=settings_dropdown(row,"1200\n2400\n4800\n9600\n19200\n38400\n57600\n115200",260);
    row=field_row(rtu_options);
    settings_caption(row,"Parity","Match the controller's serial error check.",false);
    rtu_parity=settings_dropdown(row,"None\nEven\nOdd",260);
    row=field_row(section);
    source_apply=action_button(row,"Apply source",174,apply_source,NULL);
    rtu_test=action_button(row,"Test Connection",180,test_communication,(void *)(uintptr_t)HMI_TEST_MODBUS);
}

static void create_communication_screen(void)
{
    communication_screen=container(NULL,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(communication_screen,8,0);
    lv_obj_set_style_pad_gap(communication_screen,4,0);
    lv_obj_t *header=container(communication_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(header,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(header,4,0);
    lv_obj_set_flex_align(header,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    communication_title=label(header,"Communication Settings",TEXT,&lv_font_montserrat_24);
    lv_obj_set_flex_grow(communication_title,1);
    action_button(header,"Cancel / Back",140,close_communication,NULL);
    lv_obj_t *tabs=container(communication_screen,HEADER,LV_FLEX_FLOW_ROW);
    communication_tab_bar=tabs;
    lv_obj_set_size(tabs,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(tabs,4,0);
    static const char *const section_names[]={"Wi-Fi","MQTT","Modbus"};
    static const char *const section_hints[]={"Network access","Broker login","Source and RS485"};
    for(unsigned i=0;i<COMMUNICATION_TAB_COUNT;i++){
        communication_tabs[i]=action_button(tabs,section_names[i],184,switch_communication_section,(void *)(uintptr_t)i);
        settings_button_hint(communication_tabs[i],section_hints[i]);
        lv_obj_set_style_bg_color(communication_tabs[i],lv_color_hex(0x225C8B),LV_STATE_CHECKED);
    }
    settings_button_hint(action_button(tabs,"USB Import",184,start_import,NULL),"Load saved connections");
    communication_status=label(communication_screen,"",MUTED,&lv_font_montserrat_14);
    lv_obj_set_width(communication_status,lv_pct(100));
    import_panel=container(communication_screen,CARD,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(import_panel,lv_pct(100));
    lv_obj_set_flex_grow(import_panel,1);
    lv_obj_add_flag(import_panel,LV_OBJ_FLAG_HIDDEN|LV_OBJ_FLAG_SCROLLABLE);
    import_preview=label(import_panel,"",TEXT,&lv_font_montserrat_16);
    lv_obj_set_width(import_preview,lv_pct(100));
    import_apply=action_button(import_panel,"Apply import",180,apply_import,NULL);
    lv_obj_add_flag(import_apply,LV_OBJ_FLAG_HIDDEN);
    communication_form=field_group(communication_screen);
    lv_obj_set_height(communication_form,0);
    lv_obj_set_flex_grow(communication_form,1);
    lv_obj_add_flag(communication_form,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(communication_form,LV_DIR_VER);
    for(unsigned i=0;i<=SENSOR_SECTION;i++)communication_sections[i]=field_group(communication_form);
    lv_obj_t *scan=field_row(communication_sections[0]);
    settings_caption(scan,"Nearby networks","Choose a network to fill in the SSID.",false);
    wifi_scan_button=action_button(scan,"Scan Wi-Fi networks",220,start_wifi_scan,NULL);
    wifi_results=container(communication_sections[0],CARD,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(wifi_results,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_add_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    for(unsigned i=0;i<HMI_LIVE_FIELD_COUNT;i++){
        const unsigned section=i>=HMI_LIVE_HEARTBEAT_MS?SENSOR_SECTION:i>=HMI_LIVE_MQTT_URI?1:0;
        lv_obj_t *row=field_row(communication_sections[section]);
        settings_caption(row,communication_labels[i],communication_hints[i],
                         i==HMI_LIVE_MQTT_URI||i==HMI_LIVE_WIFI_SSID||i==HMI_LIVE_WIFI_PASS);
        if(i==HMI_LIVE_WIFI_SSID || i==HMI_LIVE_MQTT_URI)
            communication_ticks[i==HMI_LIVE_WIFI_SSID?0:1]=label(row,"",0x63D396,&lv_font_montserrat_16);
        lv_obj_t *field=text_field(row,364);
        communication_fields[i]=field;
        lv_textarea_set_max_length(field,hmi_live_editor_limit((hmi_live_field_t)i));
        if(is_secret_field(i)){
            lv_textarea_set_password_mode(field,true);
            lv_textarea_set_password_show_time(field,0);
        }
        lv_obj_add_event_cb(field,communication_changed,LV_EVENT_VALUE_CHANGED,(void *)(uintptr_t)i);
        if(i==HMI_LIVE_TOPIC_ENERGY)lv_textarea_set_placeholder_text(field,"hmi/energy");
        if(i==HMI_LIVE_MQTT_URI){
            lv_textarea_set_placeholder_text(field,"192.168.1.25 or broker.local");
            lv_obj_t *options=container(communication_sections[1],BACKGROUND,LV_FLEX_FLOW_ROW);
            lv_obj_set_size(options,lv_pct(100),LV_SIZE_CONTENT);
            lv_obj_set_style_pad_all(options,0,0);
            lv_obj_set_style_pad_gap(options,4,0);
            lv_obj_t *port=field_row(options);
            lv_obj_set_width(port,0);
            lv_obj_set_flex_grow(port,1);
            settings_caption(port,"Port","Broker port, usually 1883 or 8883 for TLS.",true);
            mqtt_port=text_field(port,100);
            lv_textarea_set_accepted_chars(mqtt_port,"0123456789");
            lv_textarea_set_max_length(mqtt_port,5);
            lv_obj_add_event_cb(mqtt_port,communication_changed,LV_EVENT_VALUE_CHANGED,(void *)(uintptr_t)i);
            lv_obj_t *secure=field_row(options);
            lv_obj_set_width(secure,0);
            lv_obj_set_flex_grow(secure,1);
            settings_caption(secure,"TLS","Encrypt the connection to the broker.",false);
            mqtt_tls=lv_switch_create(secure);
            lv_obj_set_size(mqtt_tls,78,42);
            lv_obj_add_event_cb(mqtt_tls,communication_changed,LV_EVENT_VALUE_CHANGED,(void *)(uintptr_t)i);
        }
        if(i==HMI_LIVE_WIFI_PASS || i==HMI_LIVE_MQTT_CID || i==HMI_LIVE_TOPIC_ENERGY){
            const hmi_live_edit_group_t group=i==HMI_LIVE_WIFI_PASS?HMI_LIVE_EDIT_WIFI:
                i==HMI_LIVE_MQTT_CID?HMI_LIVE_EDIT_MQTT:HMI_LIVE_EDIT_SENSORS;
            lv_obj_t *actions=field_row(communication_sections[section]);
            communication_apply[group]=action_button(actions,group==HMI_LIVE_EDIT_WIFI?"Apply Wi-Fi":
                group==HMI_LIVE_EDIT_MQTT?"Apply MQTT":"Apply Sensors",160,apply_communication,(void *)(uintptr_t)group);
            if(group!=HMI_LIVE_EDIT_SENSORS)
                action_button(actions,"Test Connection",180,test_communication,(void *)(uintptr_t)section);
        }
    }
    create_link_settings(communication_sections[2]);
    hmi_split_keyboard_create(&communication_keyboard,communication_screen,192);
}
static void open_communication(lv_event_t *event)
{
    const bool sensors=lv_event_get_user_data(event)!=NULL;
    if(!communication_screen)create_communication_screen();
    const hmi_live_config_status_t loaded=hmi_live_editor_begin();
    clear_communication_fields();
    link_saved=(hmi_live_link_t){0};
    link_state=hmi_live_editor_link(&link_saved);
    if(link_saved.rtu)lv_obj_add_state(source_switch,LV_STATE_CHECKED);
    else lv_obj_remove_state(source_switch,LV_STATE_CHECKED);
    char address[4]={0};
    if(link_saved.slave)snprintf(address,sizeof address,"%u",(unsigned)link_saved.slave);
    lv_textarea_set_text(rtu_slave,address);
    lv_dropdown_set_selected(rtu_baud,link_saved.baud);
    lv_dropdown_set_selected(rtu_parity,link_saved.parity);
    lv_dropdown_set_selected(rtu_energy,link_saved.energy_version==2?1:0);
    source_changed(NULL);
    lv_obj_remove_state(mqtt_port,LV_STATE_DISABLED);
    lv_obj_remove_state(mqtt_tls,LV_STATE_DISABLED);
    for(unsigned i=0;i<3;i++)lv_obj_remove_state(communication_apply[i],LV_STATE_DISABLED);
    if(!wifi_scan_timer)lv_obj_remove_state(wifi_scan_button,LV_STATE_DISABLED);
    lv_obj_add_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    for(unsigned i=0;i<HMI_LIVE_FIELD_COUNT;i++){
        lv_obj_t *field=communication_fields[i];
        lv_obj_remove_state(field,LV_STATE_DISABLED);
        if(is_secret_field(i)){
            lv_textarea_set_placeholder_text(field,hmi_live_editor_has_secret((hmi_live_field_t)i)?
                "Stored - blank keeps password":"Enter password");
        }else if(i==HMI_LIVE_MQTT_URI){
            char host[sizeof(((hmi_live_config_t *)0)->mqtt_uri)],port[6];
            bool tls;
            if(hmi_live_broker_uri_split(hmi_live_editor_text(HMI_LIVE_MQTT_URI),host,sizeof host,port,&tls)){
                lv_textarea_set_text(field,host);
                lv_textarea_set_text(mqtt_port,port);
                if(tls)lv_obj_add_state(mqtt_tls,LV_STATE_CHECKED);
            }
        }else lv_textarea_set_text(field,hmi_live_editor_text((hmi_live_field_t)i));
    }
    communication_dirty[0]=communication_dirty[1]=false;
    update_communication_ticks();
    lv_label_set_text(communication_title,sensors?"Sensors":"Communication Settings");
    if(sensors)lv_obj_add_flag(communication_tab_bar,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(communication_tab_bar,LV_OBJ_FLAG_HIDDEN);
    show_communication_section(sensors?SENSOR_SECTION:HMI_TEST_WIFI);
    editing_enabled=loaded!=HMI_LIVE_CONFIG_FAILED;
    if(!editing_enabled){
        disable_communication_fields();
        lv_label_set_text(communication_status,"Storage recovery required; editing unavailable.");
    }else lv_label_set_text(communication_status,sensors?"Energy data over MQTT. Leave the topic blank to disable updates.":
        loaded==HMI_LIVE_CONFIG_LOADED?"Green checks indicate saved settings.":"Set up Wi-Fi and MQTT separately.");
    communication_open=true;
    product_ui_note_input();
    lv_screen_load(communication_screen);
    lv_obj_scroll_to_y(communication_form,0,LV_ANIM_OFF);
}

void connection_view_add_actions(lv_obj_t *actions, lv_obj_t *return_screen)
{
    back_screen=return_screen;
    settings_button_hint(action_button(actions,"Communication",180,open_communication,NULL),
                         "Wi-Fi, MQTT and RTU");
    settings_button_hint(action_button(actions,"Sensors",130,open_communication,(void *)(uintptr_t)SENSOR_SECTION),
                         "Energy updates");
}
