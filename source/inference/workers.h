#pragma once
// Use the common verified instruction set of the caller's explicit CPU set.
static int infer_cpus(uint64_t mask,unsigned *lanes,int *fast){
    unsigned features=boot_simd.verified;
    if(mask){
        features=~0u;*lanes=0;
        for(;mask;mask&=mask-1){
            unsigned id=__builtin_ctzll(mask);
            if(!worker_online(id))return 0;
            const uint8_t *page=(const uint8_t *)speed_pages[id-1];
            features&=((const Simd *)(page+JOB_SIMD))->verified;
            ++*lanes;
        }
    }
    *fast=!!(features&SIMD_AVX2);
    return 1;
}
// Check the whole set before publishing any job. Only the foreground
// posts commands. Do not displace work already assigned by an application.
static int infer_reserve(NativeInference *p){
    unsigned lanes=0;
    for(uint64_t mask=p->workers;mask&&lanes<p->batch.tiles;mask&=mask-1){
        unsigned id=__builtin_ctzll(mask);
        Worker w;
        if(!worker_snapshot(id,&w)||w.active||w.ack!=speed_pages[id-1][JOB_REQUEST/4])return 0;
        ++lanes;
    }
    p->batch.lanes=lanes;
    return 1;
}
static void infer_publish(NativeInference *p){
    uint64_t mask=p->workers;
    for(unsigned j=0;j<p->batch.lanes;j++,mask&=mask-1){
        volatile uint32_t *page=speed_pages[__builtin_ctzll(mask)-1];
        *(InferLane **)((uint8_t *)page+AP_INFER)=p->lane+j;
        uint32_t word=((page[JOB_REQUEST/4]+256)&~255u)|JOB_INFER;
        worker_publish(page,JOB_REQUEST,word);
    }
}
