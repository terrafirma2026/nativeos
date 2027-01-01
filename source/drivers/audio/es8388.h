// ES8388 on I2C. Keep the external amplifier low throughout startup.
// 12.288 MHz MCLK, I2S slave, stereo 16 bit, 48 kHz. ADC stays off.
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
enum { ES_STEPS=sizeof es_setup/sizeof *es_setup };
static int es_write(RkI2c *bus,unsigned step,unsigned speaker){
    if(step==ES_STEPS)return rk_i2c_write8(bus,ES_ADDR,0x19,0x20);
    unsigned value=es_setup[step][1];
    if(step==ES_STEPS-1&&speaker)value=0x0c;
    return rk_i2c_write8(bus,ES_ADDR,es_setup[step][0],value);
}
