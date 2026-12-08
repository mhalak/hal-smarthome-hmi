#include "hmi_split_keyboard.h"
#include "product_ui.h"
#include <string.h>

/* Keep the numeric matrix independent of the alphabet mode. The main maps
 * cover entity IDs, MQTT URIs/topics and addresses without a mode change. */
static const char *const communication_keys_lower[]={
    "q","w","e","r","t","y","u","i","o","p","\n",
    "a","s","d","f","g","h","j","k","l","_","\n",
    "z","x","c","v","b","n","m","/",":","=","\n",
    "ABC","SYM","@"," ",LV_SYMBOL_LEFT,LV_SYMBOL_RIGHT,LV_SYMBOL_BACKSPACE,LV_SYMBOL_OK,""
};
static const char *const communication_keys_upper[]={
    "Q","W","E","R","T","Y","U","I","O","P","\n",
    "A","S","D","F","G","H","J","K","L","_","\n",
    "Z","X","C","V","B","N","M","/",":","=","\n",
    "abc","SYM","@"," ",LV_SYMBOL_LEFT,LV_SYMBOL_RIGHT,LV_SYMBOL_BACKSPACE,LV_SYMBOL_OK,""
};
static const char *const communication_keys_symbols[]={
    "!","\"","#","$","%","&","'","(",")","*","\n",
    "[","]","{","}","<",">","\\","|","^","~","\n",
    "`",";","?","=",":","/","@","_","\n",
    "abc","ABC","@"," ",LV_SYMBOL_LEFT,LV_SYMBOL_RIGHT,LV_SYMBOL_BACKSPACE,LV_SYMBOL_OK,""
};
static const char *const communication_keys_numeric[]={
    "7","8","9","+","\n",
    "4","5","6","-","\n",
    "1","2","3",LV_SYMBOL_BACKSPACE,"\n",
    "0",".",",",":",""
};
#define KB_KEY 1u
#define KB_10 KB_KEY,KB_KEY,KB_KEY,KB_KEY,KB_KEY,KB_KEY,KB_KEY,KB_KEY,KB_KEY,KB_KEY
#define KB_ACTION(w) ((w)|LV_BUTTONMATRIX_CTRL_NO_REPEAT|LV_BUTTONMATRIX_CTRL_CLICK_TRIG)
#define KB_BOTTOM KB_ACTION(2),KB_ACTION(2),1,4,1,1,2,KB_ACTION(2)
static const lv_buttonmatrix_ctrl_t communication_ctrl_letters[]={KB_10,KB_10,KB_10,KB_BOTTOM};
static const lv_buttonmatrix_ctrl_t communication_ctrl_symbols[]={KB_10,KB_10,1,1,1,1,1,1,1,1,KB_BOTTOM};
#undef KB_BOTTOM
#undef KB_ACTION
#undef KB_10
#undef KB_KEY
static void set_letters(hmi_split_keyboard_t *kb,const char *const map[],const lv_buttonmatrix_ctrl_t ctrl[])
{
    /* LVGL keyboard widget mode maps are global; local matrices isolate screens. */
    lv_buttonmatrix_set_map(kb->letters,map);
    lv_buttonmatrix_set_ctrl_map(kb->letters,ctrl);
}
void hmi_split_keyboard_hide(hmi_split_keyboard_t *kb)
{
    kb->field=NULL;
    if(kb->row)lv_obj_add_flag(kb->row,LV_OBJ_FLAG_HIDDEN);
}
void hmi_split_keyboard_show(hmi_split_keyboard_t *kb,lv_obj_t *field)
{
    if(!kb->row||!field)return;
    if(kb->field!=field)set_letters(kb,communication_keys_lower,communication_ctrl_letters);
    kb->field=field;
    lv_obj_remove_flag(kb->row,LV_OBJ_FLAG_HIDDEN);
}
static void key_pressed(lv_event_t *event)
{
    hmi_split_keyboard_t *kb=lv_event_get_user_data(event);
    lv_obj_t *field=kb->field;
    if(!field)return;
    lv_obj_t *matrix=lv_event_get_target(event);
    const char *key=lv_buttonmatrix_get_button_text(matrix,lv_buttonmatrix_get_selected_button(matrix));
    if(!key)return;
    if(strcmp(key,"ABC")==0)set_letters(kb,communication_keys_upper,communication_ctrl_letters);
    else if(strcmp(key,"abc")==0)set_letters(kb,communication_keys_lower,communication_ctrl_letters);
    else if(strcmp(key,"SYM")==0)set_letters(kb,communication_keys_symbols,communication_ctrl_symbols);
    else if(strcmp(key,LV_SYMBOL_BACKSPACE)==0)lv_textarea_delete_char(field);
    else if(strcmp(key,LV_SYMBOL_LEFT)==0)lv_textarea_cursor_left(field);
    else if(strcmp(key,LV_SYMBOL_RIGHT)==0)lv_textarea_cursor_right(field);
    else if(strcmp(key,LV_SYMBOL_OK)==0)hmi_split_keyboard_hide(kb);
    else lv_textarea_add_text(field,key);
    product_ui_note_input();
}
void hmi_split_keyboard_create(hmi_split_keyboard_t *kb,lv_obj_t *parent,int32_t height)
{
    kb->row=lv_obj_create(parent);
    lv_obj_remove_style_all(kb->row);
    lv_obj_remove_flag(kb->row,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(kb->row,lv_pct(100),height);
    lv_obj_set_flex_flow(kb->row,LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(kb->row,3,0);
    lv_obj_set_style_pad_gap(kb->row,8,0);
    lv_obj_set_style_bg_color(kb->row,lv_color_hex(0x202B37),0);
    lv_obj_set_style_bg_opa(kb->row,LV_OPA_COVER,0);
    kb->letters=lv_buttonmatrix_create(kb->row);
    lv_obj_set_size(kb->letters,0,lv_pct(100));
    lv_obj_set_flex_grow(kb->letters,1);
    set_letters(kb,communication_keys_lower,communication_ctrl_letters);
    kb->numbers=lv_buttonmatrix_create(kb->row);
    lv_obj_set_size(kb->numbers,204,lv_pct(100));
    lv_buttonmatrix_set_map(kb->numbers,communication_keys_numeric);
    lv_buttonmatrix_set_button_ctrl_all(kb->numbers,LV_BUTTONMATRIX_CTRL_CLICK_TRIG|LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    lv_obj_t *matrices[]={kb->letters,kb->numbers};
    for(unsigned i=0;i<2;i++){
        lv_obj_set_style_pad_all(matrices[i],3,0);
        lv_obj_set_style_pad_gap(matrices[i],4,0);
        lv_obj_set_style_text_font(matrices[i],&lv_font_montserrat_16,LV_PART_ITEMS);
        lv_obj_add_event_cb(matrices[i],key_pressed,LV_EVENT_VALUE_CHANGED,kb);
    }
    hmi_split_keyboard_hide(kb);
}
