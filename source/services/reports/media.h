#pragma once
static void skl_media_info(Report *r){
    if(!vcs_present()){SAY("No HD 530");return;}
    SAY("VCS ");DEC(vcs.state);SAY(" | interrupts ");DEC(vcs.irq_count);
    if(vcs.error){SAY(" | ");SAY(vcs.error);}
    if(!vcs.pte)return;
    SAY(" | fence ");DEC(*vcs_fence());SAY(" / ");DEC(vcs.ticket);ENDL();
    SAY("Head ");HEX(vcs_read(0x12034),8);SAY(" tail ");HEX(vcs_read(0x12030),8);
    SAY(" mode ");HEX(vcs_read(0x1209c),8);SAY(" IIR ");HEX(vcs_read(0x44318),8);
    SAY(" errors ");HEX(vcs_read(0x120b0),8);
    if(vcs.gt_ratio){
        ENDL();SAY("GT MHz | initial ");DEC((vcs.gt_initial*50+1)/3);
        SAY(" | requested ");DEC(vcs.gt_ratio*50/3);
        SAY(" | current ");DEC(((vcs_read(GT_STAT)>>23)*50+1)/3);
    }
    if(vcs.surface.width){
        ENDL();SAY("AVC ");DEC(vcs.frames);SAY(" | MFD ");HEX(vcs.error_flags,8);
        SAY(" | MB ");HEX(vcs.blocks,8);SAY(" | ticks ");DEC(vcs.elapsed);
    }
}
static const char *media_decode_file(const char *path,Report *r,int remote_io){
    uint8_t *input=NULL;
    unsigned bytes=ws_read_blob(remote_io,path,&input,MFX_MAX);
    if(!bytes)return "Cannot read H.264 access unit";
    int ok=vcs_decode(input,bytes,NULL,NULL);
    native_release(input);
    if(!ok)return "Need idle VCS and baseline IDR";
    SAY("Decode submitted");return NULL;
}
// Diagnostic readback only. Convert a complete hardware frame to conventional
// tightly packed NV12 for comparison with an independent software decoder.
static const char *media_save_file(const char *path,Report *r,int remote_io){
    if(vcs.state!=VCS_READY||!vcs.frames)return "No decoded frame";
    VcsSurface s=vcs.surface;
    unsigned bytes=s.width*s.height*3/2;
    uint8_t *dst=native_pages((bytes+4095)/4096);
    if(!dst)return "Memory unavailable";
    const uint8_t *src=vcs.mem+MFX_OUTPUT;
    for(unsigned j=0;j<s.height*3/2;j++){
        unsigned y=j<s.height?j:j-s.height+s.uv;
        for(unsigned i=0;i<s.width;i+=16)
            __builtin_memcpy(dst+j*s.width+i,src+video_y_offset(s.pitch,i,y),16);
    }
    int rc=ws_create_blob(remote_io,path,dst,bytes);
    native_release(dst);
    if(rc)return "Cannot save NV12";
    SAY("NV12 bytes ");DEC(bytes);return NULL;
}
