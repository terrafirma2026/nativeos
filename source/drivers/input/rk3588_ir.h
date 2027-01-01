// Receive only after a local learn request. The interrupt records complete
// frames. Foreground dispatch translates learned buttons to desktop keys.
#include "drivers/board/rk3588_gpio.h"
#include "nec.h"
enum { IR_BANK=4, IR_PIN=11, IR_BIT=1<<IR_PIN, IR_KEYS=6 };
static struct {
    RkEdge edge;
    NecDecoder decoder;
    unsigned irq,count;
    volatile unsigned active;
    uint32_t map[IR_KEYS];
    volatile uint32_t queue[4],head,tail;
} ir;
static void ir_discover(const void *dt){
    static const RkPins pins={IR_BANK,0,1,{{IR_PIN,0}}};
    int n=fdt_node_offset_by_compatible(dt,-1,"gpio-ir-receiver");
    const fdt32_t *p=rk_cells(dt,n,"gpios",3);
    if(!enabled_node(dt,n)||!p||arm_count==ARM_DEVICES||ir.irq||
       fdt32_to_cpu(p[1])!=IR_PIN||fdt32_to_cpu(p[2])!=1||!rk_pins_declared(dt,n,&pins))return;
    int bank=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(p[0]));
    if(bank<0||bank!=fdt_path_offset(dt,"gpio4")||spi(dt,bank)!=313)return;
    ir.irq=313;
    device("Infrared receiver",rk_gpio(IR_BANK),0x098000,ir.irq,"GPIO IR");
}
static const char *ir_status(void){
    static const char *const step[]={
        "Press Up, Down, Left, Right, OK and Back in order",
        "Press Down","Press Left","Press Right","Press OK","Press Back","IR navigation ready"
    };
    return step[ir.count];
}
const char *board_ir(int action){
    if(!ir.irq)return "No infrared receiver";
    if(action&&ir.active){
        rk_edge_stop(&ir.edge,IR_BANK,IR_PIN,ir.irq);
        ir.active=ir.head=ir.tail=ir.count=0;
    }
    if(action>0){
        if(hz<100000||hz>1000000000)return "IR timer unavailable";
        ir.decoder=(NecDecoder){.unit=(hz*9+8000)/16000};
        ir.active=1;
        if(!rk_edge_start(&ir.edge,IR_BANK,IR_PIN,ir.irq)){
            ir.active=0;
            return "IR pin or interrupt unavailable";
        }
    }
    return ir.active?ir_status():"IR off";
}
static int ir_irq(unsigned id){
    if(id!=ir.irq||!ir.active)return 0;
    uintptr_t base=rk_gpio(IR_BANK);
    if(!(read32(base+0x50)&IR_BIT))return 1;
    uint64_t tick=arm_ticks();
    int high=read32(base+0x70)&IR_BIT;
    rk_bits(base+0x60,IR_BIT,IR_BIT);
    unsigned code=nec_edge(&ir.decoder,tick,high);
    if(code){
        unsigned next=(ir.tail+1)&3;
        if(next!=ir.head){ir.queue[ir.tail]=code;ir.tail=next;}
    }
    return 1;
}
static inline int ir_pending(void){return ir.head!=ir.tail;}
static void ir_dispatch(void){
    static const uint8_t keys[IR_KEYS]={82,81,80,79,40,41};
    unsigned event=ir.queue[ir.head],code=event&~NEC_REPEAT;
    ir.head=(ir.head+1)&3;
    if(ir.count&&((ir.map[0]^code)&65535))return;
    for(unsigned i=0;i<ir.count;i++)if(ir.map[i]==code){
        if(ir.count==IR_KEYS&&(i<4||!(event&NEC_REPEAT)))arm_key(keys[i],0);
        return;
    }
    if(ir.count<IR_KEYS&&!(event&NEC_REPEAT))ir.map[ir.count++]=code;
}
