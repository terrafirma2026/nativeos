// ES8388 on I2C. Keep the external amplifier low throughout startup.
// 12.288 MHz MCLK, I2S slave, stereo 16 bit, 48 kHz. Keep the unused converter off.
enum { ES_ADDR=0x11, ES_OUTPUT=0x04 };
static const uint8_t es_setup[][2]={
    {0x19,0x24}, // mute and soft ramp
    {0x03,0xff},{ES_OUTPUT,0xc0}, // converters off
    {0x00,0x12},{0x01,0x50},{0x08,0x00},
    {0x17,0x18},{0x18,0x02},{0x2b,0x80}, // 256 clocks per frame
    {0x27,0x90},{0x2a,0x90}, // left and right DAC only
    {0x1a,0x00},{0x1b,0x00}, // digital gain, volume set by the PCM mixer
    {0x2e,0x12},{0x2f,0x12},{0x30,0x12},{0x31,0x12}, // -12 dB
    {0x02,0},{ES_OUTPUT,0x30}
};
static const uint8_t es_input[][2]={
    {0x19,0x24},{0x03,0xff},{ES_OUTPUT,0xc0},
    {0x00,0x12},{0x01,0x50},{0x08,0x00},
    {0x0f,0x04},{0x09,0x66}, // ADC muted, 18 dB input gain
    {0x0a,0xf0},{0x0b,0x82}, // differential pair 2
    {0x0c,0x0c},{0x0d,0x02}, // 16-bit I2S, 256 clocks per frame
    {0x10,0},{0x11,0},{0x2b,0x80},{0x02,0},{0x03,0}
};
enum { ES_STEPS=sizeof es_setup/sizeof *es_setup, ES_RX_STEPS=sizeof es_input/sizeof *es_input };
static int es_write(RkI2c *bus,unsigned step,unsigned input,unsigned route){
    if(step==(input?ES_RX_STEPS:ES_STEPS))return rk_i2c_write8(bus,ES_ADDR,input?0x0f:0x19,input?0:0x20);
    const uint8_t *p=input?es_input[step]:es_setup[step];
    unsigned reg=p[0],value=p[1];
    if(input&&route){ // The jack is single-ended on input 1.
        if(reg==0x0a)value=0;
        if(reg==0x0b)value=2;
    }else if(!input&&route&&step==ES_STEPS-1)value=0x0c;
    return rk_i2c_write8(bus,ES_ADDR,reg,value);
}
