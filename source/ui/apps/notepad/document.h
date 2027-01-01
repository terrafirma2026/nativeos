// Local text documents. Never hold a local file handle between events.
enum { NOTE_CAP=8192, NOTE_SAVE=1, NOTE_DISCARD, NOTE_NEW, NOTE_HELP, NOTE_C_RESULT, NOTE_C_GUIDE };
static struct {
    char text[NOTE_CAP+1],path[PATH_CAP],name[PATH_CAP],status[96];
    Editor caret,filename;
    int prompt,offset,dirty,crlf,conflict,source,executable;
    unsigned revision;
} pad;
// Files previews and Notepad transfers finish on the same desktop task.
// Keep the exact bytes on disk (including CRLF) until an open or save
// succeeds. Promote the staging slot without copying the document again.
static char documents[2][NOTE_CAP+1];
static unsigned saved_slot;
static char *document_buffer(void){return documents[saved_slot^1];}
static void note_status(const char *s){copy_text(pad.status,sizeof pad.status,s);}
static void note_reset(void){
    pad.text[0]=pad.path[0]=pad.status[0]=0;
    pad.caret=(Editor){0};pad.prompt=pad.dirty=pad.offset=pad.crlf=pad.conflict=pad.source=pad.executable=0;pad.revision=ws_revision(0);
}
static int text_name(const char *s){
    const char *ext=s;
    for(;*s;s++)if(*s=='.')ext=s+1;
    char type[8];unsigned i=0;
    while(ext[i]&&i<sizeof type-1){
        char c=ext[i];type[i++]=c>='A'&&c<='Z'?c+32:c;
    }
    type[i]=0;
    return same_text(type,"txt")||same_text(type,"md")||same_text(type,"c")||
           same_text(type,"h")||same_text(type,"log")||same_text(type,"ini")||same_text(type,"napp");
}
static int note_read(const char *path){
    char *buf=document_buffer();
    unsigned a[3];
    if(!ws_idle()||ws_stat(path,0,a)||a[2]||a[0]>NOTE_CAP||(a[1]&0170000)!=0100000||
       file_transfer(path,1,buf,NOTE_CAP)!=(int)a[0])return 0;
    unsigned n=a[0];
    for(unsigned i=0;i<n;i++){
        unsigned char c=buf[i];
        if(c=='\r'&&i+1<n&&buf[i+1]=='\n')continue;
        if(c!='\n'&&c!='\t'&&(c<32||c>126))return 0;
    }
    buf[n]=0;return 1;
}
static int note_unchanged(const char *path){
    return note_read(path)&&same_text(document_buffer(),documents[saved_slot]);
}
// Recheck only after a writer closes or a name changes, and again at
// commit. A revision is an invalidation hint, not proof of a conflict.
static void note_check(void){
    if(!*pad.path||pad.revision==ws_revision(0)||!ws_idle())return;
    pad.revision=ws_revision(0);
    int mismatch=!note_unchanged(pad.path);
    if(mismatch!=pad.conflict){pad.conflict=mismatch;desk.dirty=1;}
}
static int note_open(const char *path){
    if(!under_path(path,HOME_PATH)||!text_name(path))return 0;
    if(pad.dirty){
        nav_open(APP_NOTEPAD);note_status("Save or discard this document before opening another.");return 1;
    }
    if(!note_read(path))return 0;
    note_reset();
    copy_text(pad.path,PATH_CAP,path);saved_slot^=1;
    char *p=pad.text;
    for(const char *s=documents[saved_slot];*s;s++){
        if(*s=='\r')pad.crlf=1;else *p++=*s;
    }
    *p=0;nav_open(APP_NOTEPAD);return 1;
}
static void note_save_prompt(int executable){
    pad.prompt=NOTE_SAVE;pad.executable=executable;
    copy_text(pad.name,PATH_CAP,*pad.path?pad.path:pad.source?HOME_PATH "/Documents/Untitled.c":HOME_PATH "/Documents/Untitled.txt");
    if(executable){
        unsigned end=str_count(pad.name);
        while(end&&pad.name[end-1]!='.'&&pad.name[end-1]!='/')end--;
        if(end&&pad.name[end-1]=='.'&&end+5<PATH_CAP)copy_text(pad.name+end,PATH_CAP-end,"nx64");
        else copy_text(pad.name,PATH_CAP,HOME_PATH "/Documents/Untitled.nx64");
    }
    edit_reset(&pad.filename,pad.name,0);
    pad.filename.anchor=pad.filename.pos;
    while(pad.filename.anchor&&pad.name[pad.filename.anchor-1]!='/')pad.filename.anchor--;
}
static void note_save_as(void){note_save_prompt(0);}
static int note_home_path(const char *p){
    if(!begins(p,HOME_PATH "/")||str_count(p)>PATH_CAP-7)return 0;
    const char *name=p+1;
    for(const char *s=p+1;*s;s++){
        if(*s=='/'){
            if(s==name||s[-1]=='.'||s[-1]==' ')return 0;
            name=s+1;
        }
        if(*s=='\\'||*s==':'||*s<32||*s>126)return 0;
    }
    return valid_name(name)&&str_count(name)<=250;
}
static int note_path(const char *p){return note_home_path(p)&&text_name(p);}
static inline int nx64_name(const char *p){
    unsigned len=str_count(p);
    return len>5&&p[len-6]!='/'&&same_text(p+len-5,".nx64");
}
static inline int nx64_path(const char *p){return p&&nx64_name(p)&&note_home_path(p);}
// Write a new sibling first, reject stale documents, then swap by rename.
// Neither temporary name can replace an existing file.
static int note_publish(const char *dst,uint8_t *data,unsigned len,int replace){
    unsigned a[3];
    if(!replace&&ws_stat(dst,0,a)!=2){note_status("Name unavailable. Choose another name.");return 0;}
    char tmp[PATH_CAP],old[PATH_CAP];
    append_text(append_text(tmp,dst),".new");
    append_text(append_text(old,dst),".prev");
    int r=replace&&ws_stat(old,0,a)!=2?FILE_NO_HANDLE:file_transfer(tmp,2|8|32,data,len);
    if(r<0){
        note_status(r==FILE_NO_HANDLE?"Could not stage save. Check the folder and free space.":
                                      "Write failed. Original retained. Check .new file.");
        return 0;
    }
    if(replace&&ws_change(18,dst,old)){
        note_status("Original retained. New text is in .new.");return 0;
    }
    if(ws_change(18,tmp,dst)){
        if(replace&&ws_change(18,old,dst))note_status("Rename failed. Original in .prev and edits in .new.");
        else note_status("Rename failed. Check the .new file.");
        return 0;
    }
    int leftover=replace&&ws_change(13,old,NULL);
    note_status(leftover?"Saved. Previous version retained in .prev.":"Saved");
    return 1;
}
static void note_commit(const char *dst){
    unsigned len=0;
    int replace=*pad.path&&same_text(dst,pad.path);
    if(!note_path(dst)){note_status("Choose a text document under Home.");return;}
    if(!ws_idle()){note_status("Storage busy. Try again.");return;}
    if(replace&&!note_unchanged(dst)){
        note_status("File changed on disk. Use Save as.");return;
    }
    char *buf=document_buffer();
    for(const char *s=pad.text;*s;s++){
        unsigned add=pad.crlf&&*s=='\n'?2:1;
        if(len+add>NOTE_CAP){note_status("File exceeds 8 KiB. Shorten it before saving.");return;}
        if(add==2)buf[len++]='\r';
        buf[len++]=*s;
    }
    buf[len]=0;
    if(!note_publish(dst,(uint8_t *)buf,len,replace))return;
    saved_slot^=1;
    if(!replace)copy_text(pad.path,PATH_CAP,dst);
    pad.dirty=pad.prompt=pad.conflict=0;pad.revision=ws_revision(0);
}
static void note_save(const char *dst){
    ws_save_begin();
    note_commit(dst);
    ws_save_end();
    if(!pad.dirty&&!pad.prompt&&shown(APP_FILES)&&browser.mode==FILE_LIST)file_list();
}
