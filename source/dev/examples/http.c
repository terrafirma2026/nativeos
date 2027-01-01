// Minimal static HTTP/1.1 server for the single-core comparison.
// Run this window to listen, close it to stop.
#include <native.h>
#include <network.h>

static int listener;
static struct Request { unsigned bytes,matched,sent; } requests[NET_SLOTS];
static const char response[] =
    "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 9\r\n"
    "Content-Type: text/plain\r\n\r\nNativeOS\n";

static void serve(const NativeNetwork *net,int id,unsigned flags){
    struct Request *r=&requests[net_slot(id)];
    if(flags&NET_ERROR){net->close(id);return;}
    if((flags&NET_READ)&&r->matched<4){
        char data[512];
        int n=net->read(id,data,sizeof data);
        if(n<0){net->close(id);return;}
        for(int i=0;i<n&&r->matched<4;i++){
            char c=data[i];
            if(++r->bytes>4096){net->close(id);return;}
            if(c=="\r\n\r\n"[r->matched])r->matched++;
            else r->matched=c=='\r';
        }
        if(r->matched<4&&n>0)return;
    }
    if(r->matched==4){
        unsigned left=sizeof response-1-r->sent;
        int n=net->write(id,response+r->sent,left);
        if(n>=0&&(unsigned)n<left){r->sent+=n;return;}
    }else if(!(flags&NET_END))return;
    net->close(id);
}

int main(void){
    const NativeNetwork *net=native_network();
    native_window("HTTP example");
    if(!net){listener=0;native_line(0,"Waiting for network");return 0;}
    if(!listener){
        listener=net->listen(8080);
        native_line(0,listener>0?"Listening on port 8080":"Port unavailable");
        native_line(1,"Close this window to stop.");
    }
    unsigned flags;
    int id=net->next(&flags);
    if(id>0&&id==listener){
        int child=net->accept(id,0);
        if(child>0){
            struct Request *r=&requests[net_slot(child)];
            r->bytes=r->matched=r->sent=0;
        }
    }else if(id>0)serve(net,id,flags);
    return 0;
}
