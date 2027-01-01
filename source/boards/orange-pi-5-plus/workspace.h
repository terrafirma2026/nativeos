// Live uses the normal FAT workspace. No persistent target is selected.
int portable_live(void){return LIVE_DIRECT;}
unsigned portable_seed(const uint8_t **out){*out=NULL;return 0;}
unsigned workspace_sector_size(void){return 512;}
int workspace_sync(void){return 1;}
int lab_blocks(int wr,uint32_t s,unsigned n,uint8_t *b){return live_blocks(wr,s,n,b);}
int esp_blocks(int wr,uint32_t s,unsigned n,uint8_t *b){return 0;}
static void open_workspace(const BoardStorage *storage){
    arm_log(live_mount(ram)?"RAM workspace ready\n":"Workspace unavailable\n");
}
