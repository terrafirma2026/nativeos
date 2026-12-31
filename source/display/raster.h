// Logical coordinates are 1600 x 900. DrawOps use physical pixels.
// Letter coverage and colors are sampled during strip composition.
#ifndef LAB_RASTER_H
#define LAB_RASTER_H
#include "canvas.h"
#include "font/glyphs.h"
// A nested view records physical coordinates just like the root.
static Damage viewport;
static int dx(int x){return viewport.x+(int)((int64_t)x*(viewport.w?viewport.w:(int)screen.width)/1600);}
static int dy(int y){return viewport.y+(int)((int64_t)y*(viewport.h?viewport.h:(int)screen.height)/900);}
static int px(int n){int w=dx(n)-viewport.x,h=dy(n)-viewport.y;return w<h?w:h;}
static void box(int x,int y,int w,int h,uint32_t c){
    gpu_fill(dx(x),dy(y),dx(x+w)-dx(x),dy(y+h)-dy(y),display_color(c));
}
static inline const Glyph *glyph_face(unsigned glyph,int em){
    return glyphs+glyph+(em>=11&&em<=14?(em-10)*96:0);
}
static const char *label(int x,int y,int end,int size,uint32_t c,const char *text){
    int base=dy(y),em=px(size),limit=dx(end),pen=dx(x)*64;
    if(em<=0||em>511){recording->failed=1;return text;}
    for(;*text;text++){
        unsigned ch=(unsigned char)*text;
        unsigned glyph=ch==176?95:ch>=32&&ch<=126?ch-32:31;
        const Glyph *g=glyph_face(glyph,em);
        if(em>=11&&em<=14){
            int left=(pen+32)/64+g->left;
            if(left+g->w>limit)break;
            emit_op(left,base+g->top,g->w,g->h,LETTER,(em<<7)|glyph,display_color(c));
            pen+=g->advance;
            continue;
        }
        int xx=(pen+g->left*em+32)/64,yy=base+(g->top*em-32)/64;
        int w=(g->w*em+63)/64,h=(g->h*em+63)/64;
        if(em<48){
            // Pixel coverage is referenced to the same baseline for every letter.
            yy=base+((g->top*em)>>6);
            h=base+(((g->top+g->h)*em+63)>>6)-yy;
        }
        if(xx+w>limit)break;
        emit_op(xx,yy,w,h,LETTER,(em<<7)|glyph,display_color(c));
        pen+=g->advance*em;
    }
    return text;
}
static inline const unsigned char *master_row(const Glyph *g,int y){
    return (unsigned)y<(unsigned)g->h?master_ink+2u*glyph_rows[g->at+y]:NULL;
}
static inline unsigned alpha(const unsigned char *row,int x,int width){
    return row&&(unsigned)x<(unsigned)width?row[x]:0;
}
static void letter_span(const DrawOp *op,int x,int y,int n,uint32_t *dst){
    int em=op->arg>>7;
    const Glyph *g=glyph_face(op->arg&127,em);
    if(em>=11&&em<=14){
        const unsigned char *row=hinted_ink+g->at+(y-op->y)*g->w+(x-op->x);
        for(int i=0;i<n;i++)if(row[i])dst[i]=tint(dst[i],op->ink,row[i]);
        return;
    }
    // A single bilinear sample misses entire stems when the source is
    // several times larger than the output. Integrate a 4x4 coverage grid
    // over each destination pixel. The small hinted sizes above stay direct.
    if(em<48){
        unsigned step=65536u/(unsigned)em;
        int v=(y-op->y)*(int)step+(int)(step/8)-(int)(((g->top*em)&63)*step/64);
        unsigned u=(x-op->x)*step+step/8;
        const unsigned char *rows[4];
        for(int j=0;j<4;j++,v+=(int)(step/4))
            rows[j]=master_row(g,v>>10);
        for(int i=0;i<n;i++,u+=step){
            unsigned sum=0;
            for(int k=0;k<4;k++){
                unsigned col=(u+k*(step/4))>>10;
                if(col>=(unsigned)g->w)break;
                for(int j=0;j<4;j++)if(rows[j])sum+=rows[j][col];
            }
            unsigned m=(sum+8)>>4;
            // Lift partial coverage for light text on dark backgrounds.
            if(m){
                if((op->ink&0xff00)>(dst[i]&0xff00))m+=m*(255-m)>>8;
                dst[i]=tint(dst[i],op->ink,m);
            }
        }
        return;
    }
    int v=(2*(y-op->y)+1)*8192/em-128,b=v>>8,t=v&255;
    const unsigned char *upper=master_row(g,b),*lower=master_row(g,b+1);
    for(int i=0;i<n;i++){
        int u=(2*(x+i-op->x)+1)*8192/em-128,a=u>>8,s=u&255;
        unsigned top=alpha(upper,a,g->w)*(256-s)+alpha(upper,a+1,g->w)*s;
        unsigned bot=alpha(lower,a,g->w)*(256-s)+alpha(lower,a+1,g->w)*s;
        unsigned m=(top*(256-t)+bot*t)>>16;
        if(m)dst[i]=tint(dst[i],op->ink,m);
    }
}
// Interpolate directly into the retained plot. Only the sampled endpoints
// can set a new peak. Round once, after interpolation and scaling.
static inline void plot(int x,int floor,int first,int last,const uint8_t *height,
                 int scale,uint32_t line,uint32_t shade){
    if(first<0||last<first||last>=PLOT_POINTS||recording->nplots>=PLOTS){
        recording->failed=1;return;
    }
    unsigned k=recording->nplots++;
    Plot *p=recording->plots+k;
    p->view=viewport;
    p->x=x;p->floor=floor;p->shade=display_color(shade);
    p->first=first*PLOT_STEP;p->last=last*PLOT_STEP;
    int left=height[first]*scale,peak=left;
    for(int i=first;i<last;i++){
        int right=height[i+1]*scale;
        if(right>peak)peak=right;
        uint8_t *out=p->height+i*PLOT_STEP;
        if(left==right)for(int j=0;j<PLOT_STEP;j++)out[j]=left/100;
        else for(int j=0;j<PLOT_STEP;j++)
            out[j]=(left*(PLOT_STEP-j)+right*j)/(PLOT_STEP*100);
        left=right;
    }
    p->height[p->last]=left/100;
    peak/=100;
    emit_op(dx(x+p->first),dy(floor-peak-1),dx(x+p->last+1)-dx(x+p->first),
            dy(floor+2)-dy(floor-peak-1),TRACE,k,display_color(line));
}
static void plot_span(const DrawOp *op,const Plot *p,int x,int y,int n,uint32_t *dst){
    // Last logical coordinate mapping to each physical pixel. This also
    // handles a viewport smaller than the design grid.
    int width=p->view.w?p->view.w:(int)screen.width;
    int height=p->view.h?p->view.h:(int)screen.height;
    int row=p->floor-((y-p->view.y+1)*900-1)/height;
    for(int i=0;i<n;i++){
        int at=((x+i-p->view.x+1)*1600-1)/width-p->x;
        int h=p->height[at],prev=at>p->first?p->height[at-1]:h;
        int lo=prev<h?prev:h,hi=prev>h?prev:h;
        if(row>=lo-1&&row<=hi+1)dst[i]=op->ink;
        else if(row>=0&&row<h)dst[i]=p->shade;
    }
}
static void pointer_span(const DrawOp *op,int x,int y,int n,uint32_t *dst){
    // The shaft lies inside the head until row 16. Each row is one run.
    int j=y-op->y,head=j<16;
    int left=op->x+(head?0:j/2-2),right=op->x+(head?j*3/4:j/2+2);
    int l=x>left?x:left,r=x+n-1<right?x+n-1:right;
    if(l>r)return;
    uint32_t edge=display_color(0x020911),ink=j==15||j==20?edge:op->ink;
    for(int i=l;i<=r;i++)dst[i-x]=i==left||i==right?edge:ink;
}
static __attribute__((noinline)) void image_span(const GpuImage *image,const DrawOp *op,int x,int y,int n,uint32_t *row){
    unsigned sy=(unsigned)(y-op->y)*image->height/op->h;
    const uint32_t *src=image->pixels+(size_t)sy*image->pitch;
    if(!op->ink&&op->w==image->width){
        pixel_copy(row,src+(x-op->x),n);
        return;
    }
    unsigned width=op->w,pos=(x-op->x)*image->width;
    unsigned index=pos/width,rem=pos%width,step=image->width/width,frac=image->width%width;
    for(int i=0;i<n;i++){
        uint32_t pixel=src[index];
        unsigned a=op->ink?pixel>>24:255;
        if(a==255)row[i]=op->ink?pixel&0xffffff:pixel;
        else if(a)row[i]=tint(row[i],pixel,a+(a>>7));
        index+=step;rem+=frac;
        if(rem>=width){rem-=width;index++;}
    }
}
// Normal scenes and the pointer overlay share the same clipped command path.
static inline int clip_op(const DrawOp *op,unsigned y,int *l,int *r){
    if(y-(unsigned)op->y>=(unsigned)op->h)return 0;
    *l = *l>op->x ? *l : op->x;
    *r = *r<op->x+op->w ? *r : op->x+op->w;
    return *l<*r;
}
static const uint32_t *raster_layers(const SceneList *s,unsigned layers,unsigned x,unsigned y,
                                     unsigned n,uint32_t *row,const uint32_t *src){
    int start=x,end=x+n,line=y;
    unsigned band_y=y>>s->row_shift,lx=x>>s->col_shift,rx=(x+n-1)>>s->col_shift;
    Damage span={start,line,n,1};
    unsigned first=first_visible(s,span);
    // A covering fill initializes the entire row. Otherwise defer the copy
    // until a layer actually intersects, leaving empty wallpaper in place.
    if(!first){
        for(;first<layers;first++){
            Damage r=s->layers[first].bounds;
            if(line>=r.y&&line<r.y+r.h&&start<r.x+r.w&&end>r.x)break;
        }
        if(first==layers&&src)return src;
        seed_row(row,src,n);
    }
    for(unsigned i=first;i<layers;i++){
        const Layer *layer=s->layers+i;
        Damage r=layer->bounds;
        if(line<r.y||line>=r.y+r.h||start>=r.x+r.w||end<=r.x)continue;
        unsigned at=layer->first,last=at+layer->count;
        // The window interior often replaces the entire border on this strip.
        while(at+1<last&&s->ops[at+1].kind==FILL&&covers_rect(s->ops+at+1,span))at++;
        while(at<last){
            unsigned group=at/OP_GROUP,next=(group+1)*OP_GROUP;
            if(next<s->used){
                PixelBounds b=s->bands[group];
                if(band_y<b.top||band_y>b.bottom||lx>b.right||rx<b.left){at=next;continue;}
            }
            if(next>last)next=last;
            for(;at<next;at++){
                const DrawOp *op=s->ops+at;
                int l=start,e=end;
                if(!clip_op(op,y,&l,&e))continue;
                uint32_t *p=row+(l-start);
                switch(op->kind){
                case FILL:pixel_fill(p,e-l,op->ink);break;
                case BLEND:pixel_blend(p,e-l,op->ink,op->arg);break;
                case IMAGE:image_span(s->images+op->arg,op,l,line,e-l,p);break;
                case LETTER:letter_span(op,l,line,e-l,p);break;
                case TRACE:plot_span(op,s->plots+op->arg,l,line,e-l,p);break;
                case POINTER:pointer_span(op,l,line,e-l,p);break;
                }
            }
        }
    }
    return row;
}
static const uint32_t *raster_span(const void *scene,unsigned x,unsigned y,unsigned n,
                                    uint32_t *row,const uint32_t *src){
    const SceneList *s=scene;
    return raster_layers(s,s->nlayers,x,y,n,row,src);
}
#endif
