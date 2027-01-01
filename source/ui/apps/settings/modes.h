// Keep the original driver index. Resolution and refresh are two views
// over *one* set of mode tuples, never a product of two capability lists.
static int display_map_height(Bounds body){return clamp_value(body.h-162,96,340);}
static int mode_pending(void){return timing.count&&timing.choice!=timing.current;}
static unsigned mode_size(UiMode m){return (m.width<<16)|m.height;}
static void mode_rate(char *s,unsigned millihz){
    if(!millihz){append_text(s,"Default");return;}
    char *p=number(s,millihz/1000);
    unsigned fraction=millihz%1000;
    if(fraction){
        *p++='.';
        for(unsigned digit=100;fraction;digit/=10){
            *p++=(char)('0'+fraction/digit);
            fraction%=digit;
        }
    }
    append_text(p," Hz");
}
static void mode_step(int rate,int direction){
    if(display_sync()||timing.remaining)return;
    if(!timing.count){displays.message="Mode changes are unavailable on this output.";return;}
    UiMode from=timing.entries[timing.choice];
    unsigned key=rate?from.millihz:mode_size(from),target=timing.choice;
    unsigned best=~0u;
    // Unsigned subtraction wraps at both ends. Unsorted modes and
    // duplicate entries therefore need no separate index or sorting.
    for(unsigned i=0;i<timing.count;i++){
        UiMode m=timing.entries[i];
        if(rate&&mode_size(m)!=mode_size(from))continue;
        unsigned value=rate?m.millihz:mode_size(m);
        unsigned distance=direction>0?value-key:key-value;
        if(!distance)continue;
        if(target==timing.choice||distance<best||(distance==best&&m.millihz==from.millihz)){
            target=i;best=distance;
        }
    }
    if(target==timing.choice){
        displays.message=rate?"Only one refresh is available at this resolution.":"Only one resolution is available.";
        return;
    }
    timing.choice=target;
    displays.message=NULL;
}
static void mode_apply(void){
    if(display_sync()||timing.remaining||!mode_pending())return;
    unsigned id=displays.list[displays.selected].id;
    int ok=ui_try_mode(id,timing.choice,displays.revision);
    display_sync();
    if(!ok)displays.message="Display busy or mode unavailable. Detect displays and try again.";
}
static void mode_confirm(int keep){
    if(display_sync()||!timing.remaining)return;
    displays.message=NULL;
    int ok=ui_confirm_mode(keep);
    const char *status=displays.message;
    display_sync();
    if(!ok)displays.message="Display busy. Wait for the picture to stabilize.";
    else if(status)displays.message=status;
    else if(!timing.remaining)displays.message=keep?"Display settings kept.":"Display settings reverted.";
}
enum {MODE_RES_PREV,MODE_RES_NEXT,MODE_HZ_PREV,MODE_HZ_NEXT,MODE_TRY,MODE_KEEP,MODE_REVERT};
static const Button mode_buttons[]={
    {86,84,29},{218,84,29},{310,84,29},{416,84,29},{450,84,62},
    {-195,79,84},{-101,79,87}
};
static Button mode_button(Bounds bar,int id){
    Button b=mode_buttons[id];
    int gap=clamp_value((bar.w-512)/2,0,34);
    if(id==MODE_HZ_PREV||id==MODE_HZ_NEXT)b.x+=gap;
    if(id==MODE_TRY)b.x+=2*gap;
    return b;
}
static int mode_click(Bounds bar,int x,int y){
    if(timing.remaining){
        int button=button_at(bar,mode_buttons+MODE_KEEP,2,x,y);
        if(button>=0)mode_confirm(button==0);
        return 1;
    }
    if(timing.count<2)return 0;
    for(int action=0;action<=MODE_TRY;action++)if(contains(button_rect(bar,mode_button(bar,action)),x,y)){
        if(action==MODE_TRY)mode_apply();
        else mode_step(action>=MODE_HZ_PREV,action&1?1:-1);
        return 1;
    }
    return 0;
}
static void draw_modes(Bounds bar){
    int x=bar.x,y=bar.y,end=bar.x+bar.w;
    char value[64];
    if(timing.remaining){
        box(x,y+43,bar.w,102,0x0c1120);
        label(x+16,y+74,end-200,20,FG,"Keep these display settings?");
        if(timing.count){
            UiMode current=timing.entries[timing.current];
            char *p=number(append_text(number(value,current.width)," x "),current.height);
            mode_rate(append_text(p,"   /   "),current.millihz);
            label(x+16,y+101,end-200,17,DESK_DIM,value);
        }
        append_text(number(append_text(value,"Reverting in "),timing.remaining),
                    timing.remaining==1?" second":" seconds");
        label(x+16,y+127,end-200,17,DESK_ACCENT,value);
        paint_button(bar,mode_buttons[MODE_KEEP],"Keep",1);
        paint_button(bar,mode_buttons[MODE_REVERT],"Revert",0);
        return;
    }
    if(!timing.count){
        label(x,y+103,end,16,DESK_DIM,"Mode changes are unavailable on this output.");
        return;
    }
    UiMode choice=timing.entries[timing.choice];
    int can_size=0,can_rate=0;
    for(unsigned i=0;i<timing.count;i++){
        UiMode m=timing.entries[i];
        if(mode_size(m)!=mode_size(choice))can_size=1;
        else if(m.millihz!=choice.millihz)can_rate=1;
    }
    label(x,y+103,x+85,16,DESK_DIM,"Resolution");
    number(append_text(number(value,choice.width)," x "),choice.height);
    label(x+122,y+103,x+217,15,FG,value);
    Button prev=mode_button(bar,MODE_HZ_PREV),next=mode_button(bar,MODE_HZ_NEXT);
    Button apply=mode_button(bar,MODE_TRY);
    label(x+prev.x-58,y+103,x+prev.x,15,DESK_DIM,"Refresh");
    mode_rate(value,choice.millihz);
    label(x+prev.x+32,y+103,x+next.x-1,15,FG,value);
    for(int action=0;action<MODE_TRY;action++){
        if(action>=MODE_HZ_PREV?can_rate:can_size)
            paint_button(bar,mode_button(bar,action),action&1?">":"<",0);
    }
    if(mode_pending())paint_button(bar,apply,"Apply",1);
    else label(x+apply.x+3,y+103,end,15,DESK_DIM,timing.count==1?"Fixed":"Current");
}
