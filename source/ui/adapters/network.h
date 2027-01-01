static void ui_network(NetPhase phase,unsigned mbps){
    unsigned ip=phase==NET_ONLINE?wired.addr:0;
    if(panel.phase==phase&&panel.ip==ip&&panel.mbps==mbps)return;
    if(phase!=NET_ONLINE)panel.ssh=panel.identify=0;
    panel.phase=phase;panel.ip=ip;panel.mbps=mbps;
    desktop_draw();
}
