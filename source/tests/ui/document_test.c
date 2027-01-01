// In-memory file handles. No access to host files or block devices.
#define DOCUMENT_TEST
#include "desktop_fixture.h"
typedef struct { char path[512],data[NOTE_CAP+1];unsigned n;int dir; } Record;
static Record files[40],*record;
static unsigned revision,writes_to_disk;
static int fail_write,fail_install;
static Record *lookup(const char *s){
    for(unsigned i=0;i<40;i++)if(*files[i].path&&same_text(files[i].path,s))return files+i;
    return NULL;
}
static Record *create(const char *path,int dir){
    for(unsigned i=0;i<40;i++)if(!*files[i].path){
        Record *r=files+i;strcpy(r->path,path);r->dir=dir;r->data[0]=0;r->n=0;return r;
    }
    abort();
}
static void outside_edit(const char *path,const char *s){
    Record *r=lookup(path);if(!r)r=create(path,0);
    strcpy(r->data,s);r->n=strlen(s);revision++;
}
unsigned ws_revision(unsigned vol){return vol?0:revision;}
int volume_space(unsigned i,uint64_t *total,uint64_t *free){
    *total=2048;*free=1024;return i<2;
}
int ws_stat(const char *path,unsigned h,unsigned *a){
    (void)h;Record *r=lookup(path);if(!r)return 2;
    a[0]=r->n;a[1]=r->dir?0040755:0100644;a[2]=0;return 0;
}
int ws_idle(void){return !opened;}
int ws_open(const char *s,unsigned flags,unsigned *h){
    assert(!opened);record=lookup(s);
    if(flags==42){
        if(strstr(s,".new"))assert(save_active);
        if(record)return 3;
        record=create(s,0);writes_to_disk++;
    }
    if(!record)return 2;
    opened=*h=flags;entry=0;return 0;
}
int ws_next(unsigned h,char *name,unsigned *a){
    assert(h==64);
    while(entry<40){
        Record *r=files+entry++;
        if(!*r->path||!under_path(r->path,record->path)||r==record)continue;
        const char *s=r->path+strlen(record->path)+1;
        if(strchr(s,'/'))continue;
        strcpy(name,s);return ws_stat(r->path,0,a);
    }
    return 1;
}
int ws_close(unsigned h){assert(h==opened);if(h&2)revision++;opened=0;return 0;}
int ws_change(unsigned op,const char *s,const char *dst){
    Record *r=lookup(s);
    if(op==14){if(r)return 3;create(s,1);}
    else if(!r)return 2;
    else if(op==18){
        if(lookup(dst)||(fail_install&&strstr(s,".new")))return 3;
        strcpy(r->path,dst);
    }else r->path[0]=0;
    revision++;return 0;
}
int ws_io(unsigned h,int wr,uint64_t pos,uint8_t *b,unsigned n,unsigned *done){
    assert(h==opened&&!pos);
    if(wr){
        if(strstr(record->path,".new"))assert(save_active);
        if(fail_write)return 4;
        memcpy(record->data,b,n);record->data[n]=0;record->n=n;
    }else{
        if(n>record->n)n=record->n;
        memcpy(b,record->data,n);
    }
    *done=n;return 0;
}
int main(void){
    const char *p=HOME_PATH "/Documents/a.c";
    create(HOME_PATH,1);create("/efi",1);places_start();
    assert(lookup(DESKTOP_PATH)&&lookup(HOME_PATH "/Downloads")&&lookup(TRASH_PATH));
    unsigned rev=revision;places_start();assert(rev==revision);
    for(int i=0;i<APPS;i++)desk.order[i]=i,desk.windows[i].b=apps[i].initial;
    key_event(HID_F7,0);assert(foreground()==APP_NOTEPAD);
    note_key(HID_A,0);note_key(HID_ENTER,0);note_key(HID_B,MOD_SHIFT);
    assert(same_text(pad.text,"a\nB")&&pad.dirty);
    note_key(HID_S,MOD_CTRL);assert(pad.prompt==NOTE_SAVE);
    strcpy(pad.name,p);note_confirm();assert(!pad.dirty&&!pad.prompt&&same_text(lookup(p)->data,"a\nB"));
    note_key(HID_C,0);outside_edit(HOME_PATH "/unrelated","1");note_check();
    assert(!pad.conflict);note_key(HID_S,MOD_CTRL);assert(same_text(lookup(p)->data,"a\nBc"));
    note_key(HID_D,0);
    unsigned before=writes_to_disk;
    outside_edit(p,"b\nBc");note_check();assert(pad.conflict);
    note_key(HID_S,MOD_CTRL);assert(pad.dirty&&same_text(lookup(p)->data,"b\nBc")&&writes_to_disk==before);
    win_action(APP_NOTEPAD,WIN_CLOSE);assert(pad.prompt==NOTE_DISCARD&&shown(APP_NOTEPAD));
    note_key(HID_ESC,0);assert(!pad.prompt&&pad.dirty);
    note_save(DESKTOP_PATH "/copy.c");assert(!pad.dirty&&same_text(lookup(DESKTOP_PATH "/copy.c")->data,"a\nBcd"));
    refresh_desktop();assert(folder.count==1);
    assert(!note_open("/efi/foo.txt")&&!note_path("/efi/foo.txt"));
    outside_edit(p,"line\r\n");assert(note_open(p)&&pad.crlf&&same_text(pad.text,"line\n"));
    note_key(HID_X,0);note_key(HID_S,MOD_CTRL);assert(same_text(lookup(p)->data,"xline\r\n"));
    note_key(HID_A,0);ws_change(13,p,NULL);note_check();assert(pad.conflict);
    note_save(p);assert(!lookup(p)&&pad.dirty);
    note_reset();outside_edit(p,"old");assert(note_open(p));
    note_key(HID_B,0);fail_install=1;note_save(p);fail_install=0;
    assert(same_text(lookup(p)->data,"old")&&pad.dirty);
    assert(note_unchanged(p)); // A failed publish must not promote the staging slot.
    ws_change(13,HOME_PATH "/Documents/a.c.new",NULL);
    fail_write=1;note_save(p);fail_write=0;assert(pad.dirty&&same_text(lookup(p)->data,"old"));
    note_reset();file_go(HOME_PATH "/Documents");assert(browser.count==2);
    file_prompt(FILE_REMOVE);outside_edit(p,"new");file_apply();assert(lookup(p)&&begins(browser.status,"Drive contents changed"));
    file_list();file_command(ACT_SHORTCUT);refresh_desktop();assert(folder.count==2);
    desktop_open(DESKTOP_ICONS+1);assert(same_text(pad.text,"new"));
    file_list();file_prompt(FILE_REMOVE);file_apply();assert(!lookup(p)&&lookup(TRASH_PATH "/a.c"));
    file_go(TRASH_PATH);file_command(ACT_SHORTCUT);assert(lookup(HOME_PATH "/a.c"));
    assert(!opened);
#ifdef NATIVE_TINYCC
    note_reset();
    assert(nx64_path("/workspace/a.nx64")&&!nx64_path("/workspace/.nx64")&&
           !nx64_path("/workspace/../bad.nx64")&&!nx64_path("/efi/bad.nx64"));
    strcpy(pad.text,"int main(){return 7;}");pad.dirty=1;
    note_command(NOTE_CMD_BUILD);
    assert(pad.prompt==NOTE_SAVE&&pad.executable&&!local_key(HID_ENTER,0));
    assert(same_text(pad.name,HOME_PATH "/Documents/Untitled.nx64"));
    note_confirm();
    Record *exe=lookup(pad.name);
    assert(!pad.prompt&&exe&&exe->n>8&&!memcmp(exe->data,"NX64",4));
    assert(!*pad.path&&pad.dirty&&same_text(pad.text,"int main(){return 7;}"));
    before=writes_to_disk;
    note_command(NOTE_CMD_BUILD);note_confirm();
    assert(writes_to_disk==before&&pad.dirty&&!opened&&begins(pad.status,"Name unavailable"));
    note_command(NOTE_CMD_BUILD);strcpy(pad.name,"/efi/bad.nx64");note_confirm();
    assert(writes_to_disk==before&&pad.dirty&&!opened);
    note_command(NOTE_CMD_BUILD);note_key(HID_ESC,0);note_save_as();
    assert(!pad.executable&&same_text(pad.name,HOME_PATH "/Documents/Untitled.c"));
    note_key(HID_ESC,0);
    strcpy(pad.text,"int main(){return missing;}");
    note_command(NOTE_CMD_BUILD);note_confirm();
    assert(writes_to_disk==before&&pad.prompt==NOTE_C_RESULT&&note_result.error&&pad.dirty);
#endif
    puts("PASS Home, Desktop, shortcut, Trash, Notepad, same-size conflicts, stale dialog and failed save recovery");
}
