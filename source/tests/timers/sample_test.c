#include <assert.h>
#include <stdio.h>
#include "core/timers/sample.h"
int main(void){
    SampleWindow w=sample_window(100,1000000,5);
    uint64_t late=0;
    assert(!sample_take(&w,199,&late)&&w.left==5);
    assert(sample_take(&w,200,&late)&&late==0&&w.left==4);
    assert(sample_take(&w,510,&late)&&late==210&&w.left==1&&w.next==600);
    assert(!sample_take(&w,510,&late));
    assert(sample_take(&w,1200,&late)&&late==600&&!w.left&&w.count==3);
    assert(!sample_take(&w,1300,&late));
    w=sample_window(0,1000000,3);
    assert(sample_take(&w,199,&late)&&late==99&&w.left==2&&w.next==200);
    assert(sample_take(&w,300,&late)&&late==100&&!w.left&&w.count==2);
    w=sample_window(UINT64_MAX-50,1000000,1);
    assert(!sample_take(&w,48,&late));
    assert(sample_take(&w,49,&late)&&late==0);
    puts("PASS live measurement deadlines, missed periods, no catch-up burst and wrap");
}
