// One set of integer kernels instantiated at each supported vector width.
// Rows need only pixel alignment. The caller owns clipping and the tail.
#define PIXEL_NAME_(name,tag) name##_##tag
#define PIXEL_NAME(name,tag) PIXEL_NAME_(name,tag)
#define FN(name) PIXEL_NAME(name,ISA)
typedef uint32_t FN(Vec) __attribute__((vector_size(LANES*4),aligned(4),may_alias));
#define V FN(Vec)
static ATTR void FN(fill)(uint32_t *d,unsigned n,uint32_t color){
    V value=(V){0}+color;
    for(unsigned i=0;i<n;i+=LANES)*(V *)(d+i)=value;
}
static ATTR void FN(blit)(uint32_t *d,const uint32_t *s,unsigned n){
    for(unsigned i=0;i<n;i+=LANES)*(V *)(d+i)=*(const V *)(s+i);
}
#ifndef COPY_ONLY
static ATTR void FN(blend)(uint32_t *d,unsigned n,uint32_t color,unsigned a){
    // Packed red/blue and green products stay in independent 16-bit lanes.
    unsigned k=256-a,rb=(color&0xff00ff)*a,g=(color&0xff00)*a;
    for(unsigned i=0;i<n;i+=LANES){
        V p=*(V *)(d+i);
        *(V *)(d+i)=((((p&0xff00ff)*k+rb)>>8)&0xff00ff)|((((p&0xff00)*k+g)>>8)&0xff00);
    }
}
static ATTR void FN(store)(uint32_t *d,const uint32_t *s,const uint32_t *old,unsigned n){
    for(unsigned i=0;i<n;i+=LANES){
        V v=*(const V *)(s+i);
        if(old){
            V u=*(const V *)(old+i);
#if LANES==16
            unsigned diff=_mm512_cmpneq_epi32_mask((__m512i)v,(__m512i)u);
#elif LANES==8
            unsigned diff=_mm256_movemask_ps((__m256)(v!=u));
#elif defined(__aarch64__)
            if(!vmaxvq_u32(v^u))continue;
            for(unsigned j=i;j<i+LANES;j++)if(s[j]!=old[j]){
                ((volatile uint32_t *)d)[j]=s[j];COUNT_PIXELS(1);
            }
            continue;
#else
            unsigned diff=_mm_movemask_ps((__m128)(v!=u));
#endif
#ifndef __aarch64__
            if(diff!=(1u<<LANES)-1){
                for(;diff;diff&=diff-1){
                    unsigned j=i+__builtin_ctz(diff);
                    ((volatile uint32_t *)d)[j]=s[j];COUNT_PIXELS(1);
                }
                continue;
            }
#endif
        }
#if LANES==16
        _mm512_stream_si512((__m512i *)(d+i),(__m512i)v);
#elif LANES==8
        _mm256_stream_si256((__m256i *)(d+i),(__m256i)v);
#elif defined(__aarch64__)
        *(volatile V *)(d+i)=v;
#else
        _mm_stream_si128((__m128i *)(d+i),(__m128i)v);
#endif
        COUNT_PIXELS(LANES);
    }
}
#endif
#undef V
#undef FN
#undef PIXEL_NAME
#undef PIXEL_NAME_
#undef ATTR
#undef ISA
#undef LANES
#undef COPY_ONLY
