// The radio owns its RX ring until its entire command sequence finishes.
// No stack or time read is needed when the radio is offline.
static void radio_turn(UINT64 now,int foreground){
    if(radio_cancel&&!radio_busy()){radio_disconnect();return;}
    if(!wifi.scanning||radio_busy()||wifi_delay(now,1)||io_busy(&wifi))return;
    if(radio&&!task_start(&radio_task,&wifi,radio->service)&&!radio_is_quz())
        wifi_drain(now,foreground);
}
static inline UINT64 radio_window(UINT64 now,UINT64 delay){
    return wifi.scanning&&!radio_busy()?wifi_delay(now,delay):delay;
}
