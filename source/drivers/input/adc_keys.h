// One normally open button per analog channel. Reject ambiguous ladders.
// Put a dead band around the midpoint between the two declared voltages.
#pragma once
typedef struct {
    uint16_t low,high;
    volatile unsigned presses;
} AdcKey;
static int adc_key_thresholds(const void *dt,int node,unsigned reference,unsigned scale,AdcKey *key){
    unsigned up=prop(dt,node,"keyup-threshold-microvolt");
    int child=-1,n;
    fdt_for_each_subnode(n,dt,node){
        if(!enabled_node(dt,n))continue;
        if(child>=0)return 0;
        child=n;
    }
    const fdt32_t *press=dt_cells(dt,child,"press-threshold-microvolt",1);
    if(!press||!up||up>reference||!match(dt,node,"io-channel-names","buttons"))return 0;
    unsigned down=fdt32_to_cpu(*press);
    if(down>=up)return 0;
    unsigned third=(up-down)/3;
    unsigned low=(uint64_t)(down+third)*scale/reference;
    unsigned high=(uint64_t)(up-third)*scale/reference;
    if(!low||low>=high||high>=scale)return 0;
    key->low=low;key->high=high;
    return 1;
}
static unsigned adc_keys(const void *dt,int adc,AdcKey *keys,unsigned count,unsigned ref,unsigned scale){
    unsigned found=0,seen=0;
    int n=-1;
    while((n=fdt_node_offset_by_compatible(dt,n,"adc-keys"))>=0){
        const fdt32_t *p=dt_cells(dt,n,"io-channels",2);
        if(!p||!enabled_node(dt,n)||!p[0]||fdt32_to_cpu(p[0])!=fdt_get_phandle(dt,adc))continue;
        unsigned i=fdt32_to_cpu(p[1]);
        if(i>=count)continue;
        unsigned bit=1u<<i;
        if(!(seen&bit)&&adc_key_thresholds(dt,n,ref,scale,keys+i))found|=bit;
        else found&=~bit;
        seen|=bit;
    }
    return found;
}
