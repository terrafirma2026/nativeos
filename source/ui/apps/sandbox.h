static const char *sandbox_title(char *out){
    copy_text(append_text(out,"Local app   /   "),sizeof sandbox_view.title,sandbox_view.title);
    return out;
}
static int draw_sandbox(Bounds b){
    int x=b.x+32,end=b.x+b.w-32,y=b.y+APP_TOP+52;
    static const int offsets[]={0,68,160,196};
    static const int sizes[]={20,44,18,18};
    for(int row=body_row;row<NAPP_ROWS;row++){
        const char *s=sandbox_view.line[row];
        int size=row==1&&str_count(s)>22?20:sizes[row];
        label(x,y+offsets[row],end,size,row==1?0x88dbff:FG,s);
        if(body_pause(row+1))return 0;
    }
    if(sandbox_view.maximum){
        unsigned n=sandbox_view.level;
        if(n>sandbox_view.maximum)n=sandbox_view.maximum;
        int w=(int)((uint64_t)n*(end-x)/sandbox_view.maximum);
        box(x,y+96,end-x,8,DESK_EDGE);
        if(w)box(x,y+96,w,8,0x88dbff);
    }
    statusbar(b,sandbox_view.armed?"Local app     /     Timer active     /     Esc to stop":
                                   "Local app     /     No timer     /     Esc to stop");
    return 1;
}
