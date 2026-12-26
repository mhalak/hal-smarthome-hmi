#include "cabinet_widgets.h"
#include "cabinet_details.h"
#include "product_ui.h"
#include "cabinet_icons.inc"

typedef struct {
    const cab_record_t *record;
    const cab_asset_t *asset;
    cab_icon_t icon;
    cab_type_t missing;
} hit_t;
static struct {
    lv_obj_t *root;
    hmi_popup_t *popup;
    const cab_catalog_t *site;
    const cab_display_data_t *data;
    const cab_branch_t *branch;
    size_t index,path_index,step_index,link_index;
    hit_t hit[8],active;
    unsigned count;
} graph;

void cabinet_picture(lv_obj_t *img,cab_icon_t icon,int cx,int cy,int size)
{
    lv_image_set_src(img,&icons[icon]);
    lv_obj_set_pos(img,cx-34,cy-34);
    lv_image_set_scale(img,(uint32_t)(size*256/68));
    lv_obj_remove_flag(img,LV_OBJ_FLAG_CLICKABLE);
}

void cabinet_graph_refresh_popup(void)
{
    const hit_t *h=&graph.active;
    if(h->record)cabinet_record_details(graph.popup,graph.site,h->record,h->icon,NULL,graph.data->simulated);
    else if(h->asset)cabinet_asset_details(graph.popup,graph.data,h->asset,graph.branch);
    else if(h->missing)cabinet_unknown_details(graph.popup,cab_type_label(h->missing),graph.branch);
}

static void inspect(lv_event_t *e)
{
    product_ui_note_input();
    hmi_popup_close(graph.popup);
    graph.active=*(const hit_t *)lv_event_get_user_data(e);
    cabinet_graph_refresh_popup();
}

static lv_obj_t *part(int x,int y,int width,int height,hit_t h,bool focused)
{
    lv_obj_t *box=cab_box(graph.root,x,y,width,height,focused?FOCUS:CARD);
    lv_obj_set_style_bg_opa(box,focused?LV_OPA_70:LV_OPA_TRANSP,0);
    if(focused){
        lv_obj_set_style_border_width(box,1,0);
        lv_obj_set_style_border_color(box,lv_color_hex(IRIS),0);
    }
    if((h.record||h.asset||h.missing) && graph.count<sizeof graph.hit/sizeof graph.hit[0]){
        graph.hit[graph.count]=h;
        cab_click(box,inspect,&graph.hit[graph.count++]);
        lv_obj_set_style_bg_opa(box,LV_OPA_60,LV_STATE_PRESSED);
    }
    return box;
}

static void node(int cx,hit_t h,const char *label,const char *id,bool focus)
{
    lv_obj_t *o=part(cx-54,3,108,128,h,focus);
    lv_obj_t *picture=lv_image_create(o);
    cabinet_picture(picture,h.icon,53,63,76);
    if(!id)lv_obj_set_style_image_opa(picture,LV_OPA_60,0);
    lv_obj_t *name=cab_text(o,0,3,lv_pct(100),label,&cab_font14,id?TEXT:MUTED);
    lv_obj_set_style_text_align(name,LV_TEXT_ALIGN_CENTER,0);
    uint32_t color=h.icon==CI_METER||h.icon==CI_INPUT||h.icon==CI_OUTPUT?BLUE:
        h.icon==CI_RELAY?IRIS:h.icon==CI_UNKNOWN||h.icon==CI_PHASE?GOLD:TEXT;
    lv_obj_t *code=cab_text(o,0,103,lv_pct(100),id?id:"?",id && strlen(id)>9?&cab_font12:&cab_font16,id?color:GOLD);
    lv_obj_set_style_text_align(code,LV_TEXT_ALIGN_CENTER,0);
}

/* Only documented segments get a solid wire. */
void cabinet_wire(lv_obj_t *parent,int x,int y,int end,bool dashed)
{
    if(dashed){
        for(int start=x;start<end;start+=14)
            cab_box(parent,start,y-2,end-start<8?end-start:8,4,0x869eb5);
    }else{
        cab_box(parent,x,y-4,end-x,9,0x435971);
        cab_box(parent,x,y-2,end-x,5,0x93aabf);
        cab_box(parent,x,y-1,end-x,2,0xe2efff);
    }
}

static void cable(int x,int y,int end,bool dashed)
{
    cabinet_wire(graph.root,x,y,end,dashed);
}

static void pair_line(int x,int stem,int end,bool dashed)
{
    cable(x,67,stem,dashed);
    cab_box(graph.root,stem-3,32,6,70,0x8FA6BC);
    cable(stem,35,end,dashed);
    cable(stem,99,end,dashed);
    cab_box(graph.root,stem-7,60,14,14,BORDER);
    cab_box(graph.root,stem-4,63,8,8,0xDEEBF7);
}

static void tile(int x,int y,int width,int height,const cab_record_t *r,bool terminal,bool focus)
{
    const cab_icon_t icon=terminal?r->icon:CI_RELAY;
    lv_obj_t *o=part(x,y,width,height,(hit_t){.record=r,.icon=icon},focus);
    const bool big=height>80;
    const int left=big?73:59;
    cabinet_picture(lv_image_create(o),icon,big?36:29,height/2,big?66:54);
    const char *name=terminal?r->name:r->id;
    const char *line=terminal?r->location:r->address;
    if(terminal && r->address_only)line="Load not documented";
    lv_obj_t *title=cab_text(o,left,big?15:8,width-left-6,name,&cab_font14,terminal?TEXT:IRIS);
    if(big){
        lv_label_set_long_mode(title,LV_LABEL_LONG_WRAP);
        lv_obj_set_height(title,39);
    }
    cab_text(o,left,big?56:33,width-left-6,line,&cab_font12,MUTED);
    if(big && (r->warning || r->note || r->address_only))
        cab_text(o,left,80,width-left-6,r->warning?LV_SYMBOL_WARNING " Warning":
            r->note?"Mapping note":"Address only",&cab_font14,r->warning?RED:GOLD);
}

static void redraw(void);
static void next(lv_event_t *e)
{
    product_ui_note_input();
    size_t *index=lv_event_get_user_data(e);
    if(index==&graph.path_index)graph.step_index=graph.link_index=0;
    if(index==&graph.link_index)graph.step_index=0;
    (*index)++;
    redraw();
}

static void next_button(size_t *index,const char *caption)
{
    lv_obj_t *o=cab_box(graph.root,687,46,87,44,PANEL);
    cab_click(o,next,index);
    cab_text(o,7,13,78,caption,&cab_font12,BLUE);
}

static void site_graph(const cab_record_t *r)
{
    if(r->input && r->link_count){
        const size_t page=graph.link_index%((r->link_count+1)/2);
        size_t first=page*2;
        bool two=first+1<r->link_count;
        cable(104,67,180,true);
        if(two)pair_line(460,509,578,true);
        else cable(460,67,578,true);
        node(74,(hit_t){.record=r,.icon=CI_INPUT},"Input",r->address,false);
        tile(150,9,306,116,r,true,true);
        for(size_t i=0;i<(two?2u:1u);i++){
            const cab_record_t *out=cab_lookup(graph.site,r->links[first+i]);
            if(out)tile(540,two?5+64*(int)i:36,145,60,out,false,false);
        }
        if(r->link_count>2)next_button(&graph.link_index,"More >");
        return;
    }
    /* Raw signal addresses have no documented power path. */
    const cab_icon_t io=r->input?CI_INPUT:CI_OUTPUT;
    node(100,(hit_t){.record=r,.icon=io},r->input?"Input":"Output",r->address,false);
    if(!r->spare)cable(132,67,280,true);
    tile(256,9,514,116,r,true,true);
}

static void mapped_graph(const cab_inventory_t *inv)
{
    const cab_asset_t *picked=inv->assets+graph.index;
    size_t count=0;
    for(size_t i=0;i<inv->branch_count;i++)
        if(cab_branch_contains(inv->branches+i,picked->id))count++;
    size_t skip=count?graph.path_index%count:0;
    for(size_t i=0;i<inv->branch_count;i++){
        if(!cab_branch_contains(inv->branches+i,picked->id))continue;
        if(!skip){graph.branch=inv->branches+i;break;}
        skip--;
    }
    const cab_branch_t *b=graph.branch;
    if(!b){
        node(110,(hit_t){.asset=picked,.icon=cab_asset_icon(picked->type)},
             cab_type_label(picked->type),picked->label,true);
        cab_text(graph.root,215,56,540,"No documented connection path",&cab_font16,MUTED);
        return;
    }
    size_t visible=0;
    for(size_t i=0;i<b->step_count;i++)if(b->steps[i].mapping!=CAB_ABSENT)visible++;
    const size_t limit=b->ct_count?5:6;
    const size_t pages=(visible?visible-1:0)/limit+1;
    size_t offset=(graph.step_index%pages)*limit;
    size_t n=visible-offset;
    if(n>limit)n=limit;
    int space=(int)(670/(n?n:1)),last=0;
    size_t shown=0;
    bool previous_known=false;
    for(size_t i=0;i<b->step_count && shown<n;i++){
        const cab_step_t *s=b->steps+i;
        if(s->mapping==CAB_ABSENT)continue;
        if(offset){offset--;continue;}
        const cab_asset_t *asset=cab_find(inv,s->id);
        const int x=(int)shown*space+space/2;
        const bool known=asset && s->mapping==CAB_CONFIRMED;
        if(last)cable(last+31,67,x-31,!previous_known || !known || b->mapping!=CAB_CONFIRMED);
        previous_known=known;
        last=x;
        node(x,(hit_t){.asset=asset,.icon=cab_asset_icon(s->type),.missing=asset?CAB_ANY:s->type},
             cab_type_label(s->type),asset?asset->label:NULL,asset==picked);
        shown++;
    }
    if(b->ct_count){
        const cab_meter_link_t *ct=b->ct+graph.link_index%b->ct_count;
        const cab_asset_t *m=cab_find(inv,ct->meter_id),*anchor=cab_find(inv,ct->monitored_id);
        lv_obj_t *o=part(674,2,104,57,(hit_t){.asset=m,.icon=CI_METER},true);
        cab_text(o,6,6,90,"CT meter",&cab_font12,BLUE);
        lv_obj_t *t=cab_text(o,6,28,90,"",&cab_font12,TEXT);
        lv_label_set_text_fmt(t,"%s / %s",m->label,anchor->label);
    }
    if(count>1 || pages>1 || b->ct_count>1){
        /* Walk the current path to its end before wrapping to the next one. */
        const bool more_steps=graph.step_index+1<pages;
        const bool more_ct=graph.link_index+1<b->ct_count;
        size_t *cursor=more_steps?&graph.step_index:more_ct?&graph.link_index:&graph.path_index;
        lv_obj_t *o=cab_box(graph.root,674,71,104,52,PANEL);
        cab_click(o,next,cursor);
        cab_text(o,8,6,90,more_steps?"More >":more_ct?"Next CT >":count>1?"Next path >":"First >",&cab_font12,BLUE);
        cab_text(o,8,27,90,b->id,&cab_font12,TEXT);
    }
}

static void redraw(void)
{
    lv_obj_clean(graph.root);
    graph.count=0;
    graph.branch=NULL;
    if(graph.index==SIZE_MAX){
        cab_text(graph.root,24,54,725,"Inventory unavailable",&cab_font16,MUTED);
    }else if(graph.site)site_graph(graph.site->rows+graph.index);
    else mapped_graph(graph.data->inventory);
}

void cabinet_graph_draw(lv_obj_t *root,const cab_catalog_t *site,const cab_display_data_t *data,
                        size_t selection,hmi_popup_t *popup)
{
    graph.root=root;graph.site=site;graph.data=data;graph.index=selection;graph.popup=popup;
    graph.path_index=graph.step_index=graph.link_index=0;
    redraw();
}
