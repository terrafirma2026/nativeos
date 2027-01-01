// Translated i8042 bytes use the shared desktop HID usages.
static void mouse_byte(uint8_t data){
    static uint8_t packet[3],n;
    if(!n&&!(data&8))return;
    packet[n++]=data;
    if(n<3)return;
    n=0;
    if(packet[0]&192)return;
    int dx=packet[1]-((packet[0]&16)<<4),dy=packet[2]-((packet[0]&32)<<3);
    int speed=1+panel.pointer_step;
    panel.pointer=1;
    output_move(&panel.mx,&panel.my,dx*speed,-dy*speed);
    panel.buttons=packet[0]&7;
    desktop_mouse(panel.mx,panel.my,panel.buttons,0);
}
static void key_byte(unsigned data){
    // Set 1 scan code to HID usage, including the E0 navigation cluster.
    static const uint8_t keys[128]={
        0,41,30,31,32,33,34,35,36,37,38,39,45,46,42,43,
        20,26,8,21,23,28,24,12,18,19,47,48,40,224,4,22,
        7,9,10,11,13,14,15,51,52,53,225,49,29,27,6,25,
        5,17,16,54,55,56,229,85,226,44,57,58,59,60,61,62,
        63,64,65,66,67,83,71,95,96,97,86,92,93,94,87,89,
        90,91,98,99,0,0,100,68,69
    };
    static const uint8_t ext[128]={
        [28]=88,[29]=228,[53]=84,[56]=230,[71]=74,[72]=82,[73]=75,
        [75]=80,[77]=79,[79]=77,[80]=81,[81]=78,[82]=73,[83]=76,
        [91]=227,[92]=231,[93]=101
    };
    static unsigned prefix,mods,tap;
    if(data==224){prefix=1;return;}
    unsigned key=(prefix?ext:keys)[data&127];
    prefix=0;
    if(!key)return;
    if(key>=224){
        unsigned bit=1u<<(key-224);
        if(data&128){
            mods&=~bit;
            if(tap==key){desktop_key(key,mods);tap=0;}
        }else{mods|=bit;tap=(bit&MOD_GUI)?key:0;}
    }else if(!(data&128)){tap=0;desktop_key(key,mods);}
}
