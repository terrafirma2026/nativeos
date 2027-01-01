#pragma once
// VPMADDUBSW saturates adjacent pairs before the INT32 reduction.
// Check positive and negative extrema independently for unsigned inputs.
static inline int u8_safe(int x,int y,unsigned maximum){
    int positive=(x>0?x:0)+(y>0?y:0);
    int negative=(x<0?-x:0)+(y<0?-y:0);
    return maximum*positive<=32767 && maximum*negative<=32768;
}
