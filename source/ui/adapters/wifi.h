static int ui_wifi_busy(void){return radio_busy()||wifi.scanning;}
static void ui_wifi_stop(void){
    radio_disconnect();
}
static int ui_wifi_join(const char *name,const char *pass){
    extern int wifi_pmk(const char *,const char *,UINT8 *);
    UINT8 pmk[32];
    unsigned n=0;
    while(n<32&&name[n])n++;
    int ok=wifi_pmk(name,pass,pmk)&&lab_wifi_join((const UINT8 *)name,n,pmk);
    sta_clear(pmk,sizeof pmk);
    return ok;
}
static const char *ui_wifi_status(void){
    if(sta.phase!=STA_UP)return wifi.status;
    static char text[48];
    char *p=append_text(text,"WPA2 connected  ");
    for(int i=3;i>=0;i--){
        if(i<3)*p++='.';
        p=number(p,(sta.ip.addr>>(8*i))&255);
    }
    *p=0;
    return text;
}
