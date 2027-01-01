// SFTP v3 and console commands share the workspace's remote handles.
// One turn performs at most one file transfer or eight directory entries.
#include <stdint.h>
#include <string.h>

int ws_ready(void);
int ws_remote_open(const char *,unsigned,unsigned *);
int ws_remote_close(unsigned);
int ws_remote_stat(const char *,unsigned,unsigned *);
int ws_remote_next(unsigned,char *,unsigned *);
int ws_remote_io(unsigned,int,uint64_t,uint8_t *,unsigned,unsigned *);
int ws_change(unsigned,const char *,const char *);

enum { TURN=32768, RETRY=9, BAD=5, DENIED=3, FAILED=4, UNSUPPORTED=8 };
static const char *problem(unsigned r){
    switch(r){
    case 0:return "OK";
    case 1:return "EOF";
    case 2:return "No such file";
    case 3:return "Access denied";
    case BAD:return "Bad packet";
    case UNSUPPORTED:return "Unsupported";
    default:return "File operation failed";
    }
}
static int component(const uint8_t *p,unsigned n){
    if(!n||n>255||*p==' '||p[n-1]==' '||p[n-1]=='.')return 0;
    for(unsigned i=0;i<n;i++){
        unsigned c=p[i];
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9'))continue;
        if(!c||!strchr(" ._-+@()",c))return 0;
    }
    return 1;
}
static int path(char *out,const uint8_t *p,unsigned n){
    unsigned len=0;
    if(n&&*p!='/'&&!(n==1&&*p=='.')){
        memcpy(out,"/workspace",10);
        len=10;
    }
    for(unsigned i=0;i<n;){
        unsigned a=i;
        while(i<n&&p[i]!='/')i++;
        unsigned k=i-a;
        if(i<n)i++;
        if(!k||(k==1&&p[a]=='.'))continue;
        if(!component(p+a,k)||len+1+k>=512)return DENIED;
        out[len++]='/';
        memcpy(out+len,p+a,k);
        len+=k;
    }
    if(!len)out[len++]='/';
    out[len]=0;
    return 0;
}
static int next(unsigned h,char *name,unsigned *a){
    int r=ws_remote_next(h,name,a);
    if(r)return r;
    unsigned n=0;
    while(n<256&&name[n])n++;
    if(n==256)return FAILED;
    return component((uint8_t *)name,n)?0:RETRY;
}
static int transfer(unsigned h,int write,uint64_t pos,uint8_t *p,unsigned n,unsigned *done){
    unsigned moved=0;
    int r=ws_remote_io(h,write,pos,p,n,&moved);
    if(r)return r;
    if(moved>n||(write&&moved!=(n>TURN?TURN:n)))return FAILED;
    *done+=moved;
    return write&&moved<n?RETRY:0;
}
// Consume the request before reusing the frame for its response. No
// variable-length field is read until its enclosing span is available.
typedef struct {uint8_t *p;unsigned left;int error;} Packet;
static uint8_t *take(Packet *s,unsigned n){
    if(s->error)return NULL;
    if(n>s->left){s->error=BAD;return NULL;}
    uint8_t *b=s->p;
    s->p+=n;s->left-=n;
    return b;
}
static unsigned word(Packet *s){
    uint8_t *p=take(s,4);
    return p?(unsigned)p[0]<<24|(unsigned)p[1]<<16|(unsigned)p[2]<<8|p[3]:0;
}
static void get_path(Packet *s,char *dst){
    unsigned n=word(s);
    uint8_t *p=take(s,n);
    if(p)s->error=path(dst,p,n);
}
static void attrs(Packet *s){
    unsigned flags=word(s);
    if(flags>15)s->error=UNSUPPORTED;
    for(unsigned i=0;i<4;i++)if(flags&(1u<<i))take(s,i==2?4:8);
}
static void put(uint8_t *p,unsigned n){
    p[0]=n>>24;p[1]=n>>16;p[2]=n>>8;p[3]=n;
}
static void attributes(uint8_t *p,const unsigned *a){
    put(p,5);put(p+4,a[2]);put(p+8,a[0]);put(p+12,a[1]);
}
static unsigned name_reply(uint8_t *b,const char *name,const unsigned *a){
    unsigned len=strlen(name);
    b[4]=104;put(b+9,1);
    uint8_t *p=b+13;
    for(unsigned i=0;i<2;i++){
        put(p,len);memcpy(p+4,name,len);p+=4+len;
    }
    attributes(p,a);
    return (unsigned)(p+16-b);
}
// Positive length is a completed frame, zero parks on the next turn,
// negative closes a malformed session. Cursor only advances on writes.
int sftp_step(uint8_t *b,unsigned n,unsigned *cursor,int first){
    if(n<5||n>128*1024)return -1;
    Packet s={b+1,n-1,0};
    unsigned op=b[0],id=word(&s),h=0,flags=0,a[3],len=0;
    char src[512],dst[512];
    unsigned size=0;
    uint8_t *data=NULL;
    uint64_t pos=0;
    int r=0;
    if(first){
        if(op!=1||id<3)return -1;
        b[4]=2;id=3;size=9;
        goto done;
    }
    if(!ws_ready()){r=FAILED;goto done;}
    switch(op){
    case 4:case 5:case 6:case 8:case 12:
        if(word(&s)!=4){r=BAD;goto done;}
        h=word(&s);
        if(!h){r=s.error?s.error:FAILED;goto done;}
        if(op==5||op==6){
            pos=(uint64_t)word(&s)<<32;
            pos|=word(&s);
            len=word(&s);
            if(op==6)data=take(&s,len);
        }
        break;
    case 3:case 7:case 11:case 13:case 14:case 15:case 16:case 17:case 18:
        get_path(&s,src);
        if(op==18)get_path(&s,dst);
        if(op==3){
            flags=word(&s);
            if(flags>63)s.error=UNSUPPORTED;
        }
        if(op==3||op==14)attrs(&s);
        break;
    default:r=UNSUPPORTED;goto done;
    }
    if(s.error||s.left){r=s.error?s.error:BAD;goto done;}
    switch(op){
    case 3:case 11:
        r=ws_remote_open(src,op==11?64:flags,&h);
        if(!r){b[4]=102;put(b+9,4);put(b+13,h);size=17;}
        break;
    case 4:r=ws_remote_close(h);break;
    case 5:
        r=transfer(h,0,pos,b+13,len>TURN?TURN:len,cursor);
        if(!r){b[4]=103;put(b+9,*cursor);size=13+*cursor;}
        break;
    case 6:
        if(*cursor>len)return -1;
        r=transfer(h,1,pos+*cursor,data+*cursor,len-*cursor,cursor);
        break;
    case 7:case 8:case 16:case 17:
        r=ws_remote_stat(op==8?NULL:src,h,a);
        if(!r){
            if(op==16)size=name_reply(b,src,a);
            else{b[4]=105;attributes(b+9,a);size=25;}
        }
        break;
    case 12:
        r=next(h,src,a);
        if(!r)size=name_reply(b,src,a);
        break;
    default:r=ws_change(op,src,op==18?dst:NULL);break;
    }
    if(r==RETRY)return 0;
done:
    if(!size){
        const char *msg=problem(r);
        len=strlen(msg);
        b[4]=101;put(b+9,r);put(b+13,len);
        memcpy(b+17,msg,len);put(b+17+len,0);size=21+len;
    }
    put(b,size-4);put(b+5,id);
    return size;
}

typedef struct {uint8_t *p;unsigned n;} Text;
static void append(Text *t,const char *s){
    while(*s&&t->n<8192)t->p[t->n++]=*s++;
}
static void decimal(Text *t,uint64_t n,unsigned width){
    char digits[21],*p=digits+20;
    *p=0;
    do{*--p='0'+n%10;n/=10;}while(n);
    while(p>digits+20-width)*--p=' ';
    append(t,p);
}
static unsigned split(const uint8_t *p,unsigned n){
    unsigned i=0;
    while(i<n&&p[i]!=' ')i++;
    return i;
}
// Keep only a handle and reply position across turns. The caller releases
// the remote handles on completion, cancellation or a disconnected channel.
int file_command(const uint8_t *p,unsigned n,uint8_t *dst,unsigned state[2]){
    Text t={dst,state[1]};
    char file[512];
    unsigned k=split(p,n),flags=0;
    int r=0;
    if(!ws_ready()){r=FAILED;goto done;}
    if(k==2&&!memcmp(p,"ls",2))flags=64;
    else if(k==3&&!memcmp(p,"cat",3))flags=1;
    else if((k==5&&!memcmp(p,"write",5))||(k==4&&!memcmp(p,"save",4)))flags=26;
    else{r=UNSUPPORTED;goto done;}
    if(k<n)k++;
    n-=k;p+=k;
    k=flags==26?split(p,n):n;
    if(flags==26&&k==n){r=BAD;goto done;}
    if(!state[0]){
        r=path(file,p,k);
        if(!r)r=ws_remote_open(file,flags,state);
        if(r)goto done;
    }
    unsigned h=state[0],used=0;
    if(flags==64){
        for(unsigned i=0;i<8;i++){
            unsigned a[3];
            r=next(h,file,a);
            if(r==RETRY)continue;
            if(r==1){r=0;goto done;}
            if(r)goto done;
            if(t.n+300>8192){append(&t,"[more entries via SFTP]\r\n");goto done;}
            decimal(&t,((uint64_t)a[2]<<32)|a[0],10);
            append(&t," ");append(&t,file);
            append(&t,a[1]&0040000?"/\r\n":"\r\n");
        }
        r=RETRY;
    }else if(flags==1){
        uint8_t preview[4097];
        r=transfer(h,0,0,preview,sizeof preview,&used);
        if(r==1)r=0;
        if(r)goto done;
        for(unsigned i=0;i<used&&i<4096;i++){
            unsigned c=preview[i];
            if(c=='\r')continue;
            if(c=='\n')append(&t,"\r\n");
            else if(t.n<8192)dst[t.n++]=(c>=32&&c<=126)||c==9?c:'.';
        }
        append(&t,used>4096?"\r\n[preview only, use SFTP]\r\n":"\r\n");
    }else{
        // Command input is limited to 512 bytes, well under one write turn.
        r=transfer(h,1,0,(uint8_t *)p+k+1,n-k-1,&used);
        if(!r)r=ws_remote_close(h);
        if(!r){append(&t,"Saved ");decimal(&t,used,0);append(&t," bytes\r\n");}
    }
done:
    state[1]=t.n;
    if(r==RETRY)return 0;
    if(r){append(&t,problem(r));append(&t,"\r\n");return -(int)t.n;}
    return (int)t.n+1;
}
