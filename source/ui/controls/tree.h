// Preorder rows with stable application keys. Only visible indices scroll.
// Text and properties stay with the application, never in the control.
enum { TREE_CAP=420+CPU_LIMIT,TREE_PITCH=24,TREE_INDENT=18 };
// Keys use at most 55 bits. A refresh keeps the old tree on the stack
// while the new one is built, so each node occupies one machine word.
typedef struct {uint64_t key:55,depth:8,open:1;} TreeNode;
_Static_assert(sizeof(TreeNode)==8,"tree node layout");
typedef struct {
    TreeNode nodes[TREE_CAP];
    uint16_t rows[TREE_CAP];
    int count,visible,selected,offset;
} Tree;
static void tree_add(Tree *t,uint64_t key,int depth,int open){
    if(t->count<TREE_CAP)t->nodes[t->count++]=(TreeNode){key,depth,open};
}
static int tree_branch(const Tree *t,int i){
    return i+1<t->count&&t->nodes[i+1].depth>t->nodes[i].depth;
}
static uint64_t tree_value(const Tree *t){
    return t->visible?t->nodes[t->rows[t->selected]].key:0;
}
static void tree_index(Tree *t,uint64_t wanted){
    int depth=0;
    t->visible=t->selected=0;
    for(int i=0;i<t->count;i++){
        TreeNode *n=t->nodes+i;
        if(n->depth>depth)continue;
        if(n->key==wanted)t->selected=t->visible;
        t->rows[t->visible++]=i;
        depth=n->depth+n->open;
    }
}
static Scroll tree_scroll(Tree *t,Bounds area){
    return scroll_rows(area,area.y,TREE_PITCH,clamp_value(area.h/TREE_PITCH,1,TREE_CAP),
                       t->visible,&t->offset,0);
}
static void tree_reveal(Tree *t,Bounds area){
    Scroll s=tree_scroll(t,area);
    t->offset=reveal_row(s.top,t->selected,s.rows);
}
// Restore expansion, selection and viewport by key after model changes.
// A deliberate scroll away from the selected item should survive a refresh.
static void tree_restore(Tree *t,const Tree *old,Bounds area,uint64_t fallback){
    uint64_t selected=tree_value(old);
    for(int i=0;i<t->count;i++)if(tree_branch(t,i)){
        for(int j=0;j<old->count;j++)if(old->nodes[j].key==t->nodes[i].key){
            t->nodes[i].open=old->nodes[j].open;break;
        }
    }
    tree_index(t,selected);
    if(tree_value(t)!=selected)tree_index(t,fallback);
    t->offset=old->offset;
    if(old->visible&&old->selected>=old->offset&&old->selected<old->offset+area.h/TREE_PITCH)
        tree_reveal(t,area);
    else tree_scroll(t,area);
}
static void tree_toggle(Tree *t,Bounds area){
    int at=t->rows[t->selected];
    if(!tree_branch(t,at))return;
    t->nodes[at].open^=1;
    tree_index(t,t->nodes[at].key);tree_reveal(t,area);
}
static int tree_key(Tree *t,Bounds area,int key){
    if(!t->visible)return 0;
    int i=t->rows[t->selected],branch=tree_branch(t,i);
    TreeNode *n=&t->nodes[i];
    switch(key){
    case HID_LEFT:
        if(branch&&n->open)tree_toggle(t,area);
        else if(n->depth)while(t->selected>0&&t->nodes[t->rows[t->selected]].depth>=n->depth)t->selected--;
        break;
    case HID_RIGHT:
        if(branch&&!n->open)tree_toggle(t,area);
        else if(branch)t->selected++;
        break;
    case HID_ENTER:case HID_SPACE:tree_toggle(t,area);break;
    default:{
        int at=row_key(key,t->selected,area.h/TREE_PITCH,t->visible-1);
        if(at<0)return 0;
        t->selected=at;
    }
    }
    t->selected=clamp_value(t->selected,0,t->visible-1);
    tree_reveal(t,area);return 1;
}
static int tree_indent(Bounds area,const TreeNode *n){return area.x+8+n->depth*TREE_INDENT;}
static void tree_click(Tree *t,Bounds area,int x,int y){
    Scroll s=tree_scroll(t,area);
    if(!contains(area,x,y)||x>=s.track.x)return;
    int row=(y-area.y)/TREE_PITCH;
    if(row>=s.rows||row+s.top>=t->visible)return;
    t->selected=row+s.top;
    TreeNode *n=t->nodes+t->rows[t->selected];
    int left=tree_indent(area,n);
    if(x>=left-4&&x<left+17)tree_toggle(t,area);
}
typedef unsigned (*TreeLabel)(uint64_t key,char *text,unsigned cap);
// A one-unit logical border can disappear at compact density. Inset the
// square and center the sign in native framebuffer pixels instead.
static void tree_marker(int x,int y,int open){
    int u=clamp_value((px(16)+6)/12,1,4),w=9*u;
    int left=dx(x+7)-w/2,top=dy(y+12)-w/2;
    emit_op(left,top,w,w,FILL,0,display_color(DESK_DIM));
    emit_op(left+u,top+u,7*u,7*u,FILL,0,display_color(DESK_BG));
    emit_op(left+2*u,top+4*u,5*u,u,FILL,0,display_color(FG));
    if(!open)emit_op(left+4*u,top+2*u,u,5*u,FILL,0,display_color(FG));
}
static int tree_draw(Tree *t,Bounds area,TreeLabel describe){
    Scroll s=tree_scroll(t,area);
    for(int j=body_row;j<s.rows&&s.top+j<t->visible;j++){
        int row=s.top+j,i=t->rows[row],y=area.y+j*TREE_PITCH;
        const TreeNode *n=t->nodes+i;
        char text[72];
        unsigned ink=describe(n->key,text,sizeof text);
        int x=tree_indent(area,n),end=s.track.x;
        if(row==t->selected)box(area.x,y,end-area.x,TREE_PITCH,DESK_SEL);
        if(tree_branch(t,i))tree_marker(x,y,n->open);
        else box(x+4,y+10,6,6,ink);
        label(x+21,y+18,end-3,16,row==t->selected?FG:ink,text);
        if(body_pause(j+1))return 0;
    }
    scroll_draw(s);
    return 1;
}
