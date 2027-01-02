#pragma once
// Legacy Y tiling. Each 128 x 32 byte tile contains eight 16-byte
// columns. Column and row offsets can be calculated independently.
static inline unsigned video_y_offset(unsigned pitch,unsigned x,unsigned y){
    return (y&~31u)*pitch+(x>>4)*512+(y&31)*16+(x&15);
}
