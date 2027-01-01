static unsigned ir_keys,ir_key;
static void arm_key(unsigned key,unsigned mods){
    assert(!mods);
    ir_keys++;
    ir_key=key;
}
#include "drivers/input/rk3588_ir.h"

static void ir_edge(unsigned us,int high){
    now+=us*24;
    gpio4[0x70/4]=high?IR_BIT:0;
    gpio4[0x50/4]|=IR_BIT;
    assert(ir_route&&ir_irq(313)&&!(gpio4[0x50/4]&IR_BIT));
}
static void ir_nec(unsigned address,unsigned command,unsigned fault){
    unsigned word=address|(command<<16)|((command^255)<<24);
    if(fault==33)word^=1u<<24;
    ir_edge(40000,0);
    ir_edge(9000,1);
    ir_edge(4500,0);
    for(unsigned i=0;i<32;i++){
        ir_edge(i==fault?100:562,1);
        ir_edge(word&(1u<<i)?1687:562,0);
    }
    ir_edge(562,1);
}
static void ir_hold(unsigned gap){
    ir_edge(gap,0);
    ir_edge(9000,1);
    ir_edge(2250,0);
    ir_edge(562,1);
}
static void check_ir(const void *dt){
    unsigned count=arm_count;
    uint64_t t=now;
    assert(!ir.irq&&!ir_pending()&&strstr(board_ir(1),"No infrared"));
    static _Alignas(8) char alt[600*1024];
    assert(!fdt_open_into(dt,alt,sizeof alt));
    int n=fdt_node_offset_by_compatible(alt,-1,"gpio-ir-receiver");
    assert(n>0);
    assert(!fdt_setprop_u32(alt,n,"gpios",0));
    ir_discover(alt);
    assert(!ir.irq&&arm_count==count);
    ir_discover(dt);ir_discover(dt);
    assert(arm_count==count+1&&ir.irq==313&&!ir_route&&!ir.active&&!ir_irq(313));
    assert(strstr(board_ir(1),"timer"));
    hz=24000000;
    gpio4[0x78/4]=0x0101157c;
    gpio4[0x38/4]=IR_BIT|1;
    gpio4[0x18/4]=IR_BIT|8;
    cru[0x844/4]|=16;
    uint32_t *busy[]={gpio4+2,gpio4+4,gpio4+5,gpio4+0x78/4,pads+0x8088/4};
    for(unsigned i=0;i<5;i++){
        unsigned old=*busy[i];
        *busy[i]=i==0?IR_BIT:i==4?1u<<12:1;
        assert(strstr(board_ir(1),"unavailable")&&!ir.active&&!ir_route&&(cru[0x844/4]&16));
        *busy[i]=old;
    }
    route_fail=1;
    assert(strstr(board_ir(1),"unavailable")&&!ir.active&&!ir_route);
    route_fail=0;
    for(unsigned offset=0x10;offset<=0x38;offset+=8){
        if(offset==0x28)continue;
        drop_pad=rk_gpio(4)+offset;
        assert(strstr(board_ir(1),"unavailable")&&!ir.active&&!ir_route);
        assert(!gpio4[4]&&!gpio4[8]&&!gpio4[12]&&gpio4[14]==(IR_BIT|1));
        assert(gpio4[6]==(IR_BIT|8)&&(cru[0x844/4]&16));
    }
    drop_pad=0;
    assert(strstr(board_ir(1),"Up")&&ir_route&&ir.active&&!ir_irq(310));
    assert(gpio4[4]==IR_BIT&&gpio4[6]==8&&gpio4[12]==IR_BIT&&gpio4[14]==1);
    assert(ir_irq(313)&&!ir_pending());
    ir_hold(30000);
    ir_nec(0xff00,0,33);
    for(unsigned i=0;i<32;i++)ir_nec(0xabcd,10,i);
    assert(!ir_pending()&&!ir.count);
    for(unsigned i=0;i<6;i++){
        ir_nec(0xabcd,i+10,32);
        assert(ir_pending());
        ir_dispatch();
        assert(ir.count==i+1&&!ir_keys&&!ir_pending());
        if(!i){
            ir_nec(0xabcd,10,32);ir_dispatch();
            ir_nec(0xff00,11,32);ir_dispatch();
            ir_hold(28000);ir_dispatch();
            assert(ir.count==1&&strstr(board_ir(0),"Down"));
        }
    }
    assert(strstr(board_ir(0),"ready"));
    unsigned key[]={82,81,80,79,40,41};
    for(unsigned i=0;i<6;i++){
        ir_nec(0xabcd,i+10,32);
        assert(ir_pending());
        unsigned old=ir_keys;
        ir_dispatch();
        assert(ir_keys==old+1&&ir_key==key[i]);
        ir_hold(29000);assert(ir_pending());ir_dispatch();
        ir_hold(97000);assert(ir_pending());ir_dispatch();
        assert(ir_keys==old+(i<4?3:1));
        ir_hold(200000);assert(!ir_pending());
    }
    ir_nec(0xabcd,10,32);ir_nec(0xabcd,11,32);ir_nec(0xabcd,12,32);ir_nec(0xabcd,13,32);
    for(unsigned i=0;i<3;i++){assert(ir_pending());ir_dispatch();assert(ir_key==key[i]);}
    assert(!ir_pending());
    ir_nec(0xabcd,10,32);
    assert(strstr(board_ir(-1),"off")&&!ir_pending()&&!ir_route&&!ir.active&&!ir.count);
    assert(!gpio4[4]&&!gpio4[8]&&!gpio4[12]&&gpio4[14]==(IR_BIT|1));
    assert(gpio4[6]==(IR_BIT|8)&&(cru[0x844/4]&16));
    // A standard eight-bit address and command zero must be learnable.
    gpio4[6]=8;
    assert(strstr(board_ir(1),"Up"));
    ir_nec(0xff00,0,32);
    assert(ir_pending());ir_dispatch();
    assert(ir.count==1&&ir.map[0]==(NEC_NEW|0xff00));
    ir_nec(0xff00,1,32);
    assert(ir_pending()&&strstr(board_ir(1),"Up")&&!ir.count&&!ir_pending());
    assert(strstr(board_ir(-1),"off")&&gpio4[6]==8);
    memset(&ir,0,sizeof ir);
    ir_keys=0;
    memset(gpio4,0,sizeof gpio4);cru[0x844/4]&=~16u;
    arm_count=count;now=t;hz=1000;
    puts("PASS infrared GPIO ownership, learn, six navigation keys, repeats, queue and teardown");
}
