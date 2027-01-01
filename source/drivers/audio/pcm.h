// A short original notification ping. Integer phase and a decaying envelope.
// No PCM assets or floating-point state. The last sample fades to zero.
enum { PCM_FRAMES=8192 };
static inline void pcm_ping(int16_t *dst,unsigned first,unsigned frames,unsigned channels,unsigned volume){
    for(unsigned j=0;j<frames;j++){
        int i=(int)(first+j);
        unsigned phase=(i+1)*871u;
        int x=(phase&32767)-16384;
        int y=(16384*16384-x*x)>>14;
        if(phase&32768)y=-y;
        int env=i<192?i*40:i<PCM_FRAMES?PCM_FRAMES-1-i:0;
        int sample=(((y*env)>>13)*(int)(volume*volume))/10000;
        for(unsigned k=0;k<channels;k++)*dst++=(int16_t)sample;
    }
}
static unsigned pcm_peak(const volatile int16_t *data,unsigned samples){
    unsigned peak=0;
    for(unsigned j=0;j<samples;j++){
        int v=data[j];unsigned mag=v<0?-v:v;
        if(mag>peak)peak=mag;
    }
    return peak*100/32768;
}
