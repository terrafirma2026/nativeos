static void task_glyph(int x,int y,int i,int col){
  static const unsigned short ink[][16]={
   {0,0,0x7000,0x77fe,0x7000,0,0x7000,0x77fe,0x7000,0,0x7000,0x77fe,0x7000,0,0,0},
   {0,0x7ffe,0x4002,0x4002,0x4042,0x4442,0x4442,0x4452,0x5452,0x5452,0x4002,0x7ffe,0,0x180,0x0ff0,0},
   {0,0x180,0xda0,0x1ff8,0x300c,0x23c4,0x4662,0x6446,0x6446,0x4662,0x23c4,0x300c,0x1ff8,0xda0,0x180,0},
   {0,0x1248,0x3ffc,0x2004,0xe007,0x27e4,0x2424,0xe427,0x2424,0x27e4,0xe007,0x2004,0x3ffc,0x1248,0,0},
   {0,0x3ff8,0x2008,0x2fc8,0x2008,0x2fc8,0x2008,0x2fc8,0x2008,0x2f88,0x2008,0x2038,0x2030,0x3fe0,0,0}
  };
  // Record one span per run, keeping the full desktop inside its scene budget.
  for(int j=0;j<16;j++){
      unsigned row=ink[i][j];
      while(row){
          int first=__builtin_ctz(row);
          unsigned run=row|(row-1);
          int last=__builtin_ctz(~run);
          box(x+16-last,y+j,last-first,1,col);
          row&=run+1;
      }
  }
}
static void task_icon(int x,int y,int i){
 switch(i){
 case 0: case 4:rect(x,y+1,20,16,2,i?0x82befe:GREEN);box(x+2,y+4,16,11,0x14213d);
 if(i){stroke(x+4,y+6,x+7,y+9,1,FG);stroke(x+7,y+9,x+4,y+12,1,FG);box(x+9,y+12,6,1,FG);}
 else{box(x+4,y+9,2,4,GREEN);box(x+9,y+6,2,7,GREEN);box(x+14,y+8,2,5,GREEN);}
 break;
 case 1:rect(x,y+2,10,5,1,0xe7882f);rect(x,y+5,20,12,2,0xe7882f);box(x+2,y+6,16,3,0xffefd4);rect(x,y+8,20,9,2,0xffaf3c);break;
 case 2:rect(x+2,y,15,19,2,0x80c3eb);box(x+3,y+3,13,14,0xd3eaff);for(int j=0;j<3;j++)box(x+5,y+6+4*j,9,1,0x5786b5);break;
 case 3:task_glyph(x+2,y+1,2,0xc3aeff);break;
 case 5:rect(x+1,y+6,18,12,2,0xf8aa76);box(x+6,y+1,8,6,0xf8aa76);box(x+8,y+3,4,3,DESK_BG);box(x+8,y+10,4,4,0x9e4526);break;
 case 6:task_glyph(x+2,y+1,1,BLUE);break;
 }
}
