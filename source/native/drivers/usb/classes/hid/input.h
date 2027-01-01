// Consume a report before its DMA slice is rearmed. UI updates use values only.
static int keyboard_input(BootKeyboard *keyboard,const HidKeys *plan,unsigned *keys,const UINT8 *data,unsigned n){
    const UINT8 *report=hid_keyboard(plan,data,n);
    if(!report)return 0;
    *keys+=keyboard_report(keyboard,report,ticks(),hz);
    desktop_keys_changed();
    repeat_hint(keyboard->due);
    return 1;
}
static void desktop_mouse(int,int,int,int);
static int mouse_decode(const MouseInput *m,const UINT8 *p,unsigned got,HidMotion *motion){
    motion->buttons=m->buttons;
    if(m->layout.count)return hid_decode(&m->layout,p,got,motion);
    if(got<3)return 0;
    *motion=(HidMotion){(int8_t)p[1],(int8_t)p[2],0,p[0]&7};
    return 1;
}
static void mouse_apply(MouseInput *m,HidMotion motion){
    m->reports++;
    if(!motion.x&&!motion.y&&!motion.wheel&&motion.buttons==m->buttons)return;
    m->buttons=motion.buttons;
#ifdef NATIVE_SAVER_H
    if(m->wake_held||saver_input()){
        m->wake_held=!!m->buttons;
        return;
    }
#endif
    if(!panel.pointer)output_center(&panel.mx,&panel.my);
    panel.pointer=1;
    // Scale relative motion before clipping and monitor transitions.
    int speed=1+panel.pointer_step;
    output_move(&panel.mx,&panel.my,motion.x*speed,motion.y*speed);
    panel.buttons=m->buttons;
    desktop_mouse(panel.mx,panel.my,panel.buttons,motion.wheel);
}
