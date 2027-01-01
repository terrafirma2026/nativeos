#ifndef NATIVE_BLANK_OPTIONS_H
#define NATIVE_BLANK_OPTIONS_H
// The display control and the settings file accept the same idle intervals.
static const unsigned char blank_options[]={0,1,2,5,10,15,30,60};
static inline unsigned blank_index(unsigned minutes){
    unsigned i=0;
    while(i<sizeof blank_options&&blank_options[i]!=minutes)i++;
    return i;
}
static inline int blank_minutes_valid(unsigned minutes){
    return blank_index(minutes)<sizeof blank_options;
}
#endif
