#pragma once
// Two pointwise projections separated by a 2x2 average. The second
// projection has two unaligned signed biases and signed weights.
static const uint8_t model_example[]={
    'N','I','M','1',3,0,10,0, 2,0,0,0, 2,0,0,0, 1,0,0,0,
    1,0,20,0, 1,0,0,0, 1,0,1,0,1,0,1,0, 0,0,0,0,0,0,0,0, 2,
    4,0,0,0, 0,0,0,0, 2,0,2,0,1,0,1,0, 0,0,0,0,0,0,0,0,
    1,0,100,1, 2,0,0,0, 1,0,1,0,1,0,1,0, 0,0,0,0,0,0,0,0,
    1,0,0,0, 254,255,255,255, 3,255
};
