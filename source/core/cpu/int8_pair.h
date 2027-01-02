#pragma once
// VPMADDUBSW saturates adjacent pairs before the INT32 reduction.
// Check positive and negative extrema independently for unsigned inputs.
static inline int u8_safe(int x,int y,unsigned maximum){
    // With signed bytes, opposite signs cannot saturate a pair. For
    // equal signs the full-range U8 bound is floor(32767 / 255) = 128.
    if(maximum==255)return (unsigned)(x+y+128)<=256;
    int positive=(x>0?x:0)+(y>0?y:0);
    int negative=(x<0?-x:0)+(y<0?-y:0);
    return maximum*positive<=32767 && maximum*negative<=32768;
}
