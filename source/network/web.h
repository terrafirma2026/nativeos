// The network executor owns the transfer, the desktop owns disk changes.
// The command accepts only a user-initiated request for our fixed catalogue.
#include "https/client.h"
static void web_info(const char *s){
    store_status=s;
    refresh_status=1;
}
static void web_request(void){
    if(!web_online||!web_network()){web_info("Download needs Ethernet, DHCP with DNS and CPU entropy.");return;}
    if(web_state!=WEB_IDLE||store_busy){web_info("An update is already in progress.");return;}
    web_state=WEB_PENDING;
    web_info("Checking GitHub Pages over HTTPS...");
}
unsigned lab_web_start(void){
    if(web_state!=WEB_PENDING)return 0;
    web_state=WEB_ACTIVE;
    return wired.route.dns;
}
void lab_web_finish(unsigned failure){
    outbound=(WebRoute){0};
    // Erase the TLS session immediately. Only the public catalogue survives.
    native_tls_clear();
    if(!failure&&!web_complete(&web_response))failure=4;
    web_state=failure?WEB_IDLE:WEB_READY;
    if(!failure)web_info("Download complete. Checking signature...");
    else web_info(failure==1?"No route to the server. Check DHCP and the gateway.":
        failure==2?"Could not resolve GitHub Pages. Check DNS.":
        failure==3?"Connection interrupted. Offline catalogue retained.":
        failure==5?"Download timed out. Offline catalogue retained.":
        "HTTPS check failed. Check the clock and network.");
}
static void web_commit(void){
    store_download(web_response.raw,web_response.length);
    web_state=WEB_IDLE;
    refresh_status=1;
}
