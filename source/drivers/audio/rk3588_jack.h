// Insertion updates the visible connector. Removal never redirects
// private playback to the speaker, or changes a saved output selection.
static RkSense jack;
static int jack_empty;
static char jack_label[]="Headphones (out)";
const char *board_headphones(void){return jack.sample?jack_label:"Headphones";}
static void jack_level(void){
    int empty=!(read32(rk_gpio(1)+0x70)&(1u<<27));
    if(empty==jack_empty)return;
    jack_empty=empty;
    jack_label[10]=empty?' ':'\0';
    if(empty&&!au.input&&!au.route&&au.phase!=AU_IDLE)audio_end(-1);
    arm_display_changed();
}
static void jack_attach(const void *dt){
    static const RkPins pins={1,0,1,{{27,0}}};
    // GPIO1_D3 is active high on the 5 Plus. Older U-Boot trees
    // describe this same pad as active low (upstream DT correction).
    int node=fdt_path_offset(dt,"/sound");
    if(fdt_node_check_compatible(dt,0,"xunlong,orangepi-5-plus"))return;
    if(!board_audio_ready()||!enabled_node(dt,node)||!rk_pins_declared(dt,node,&pins)||
       rk_gpio_flags(dt,node,"simple-audio-card,hp-det-gpios",1,27)<0||
       spi(dt,fdt_path_offset(dt,"gpio1"))!=SENSE_IRQ||!rk_sense_start(&jack,27,jack_level))return;
    jack_empty=-1;
    jack_level();
}
