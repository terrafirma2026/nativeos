// Host companion for Notepad. Input follows the exact same bounded
// language and instruction interpreter, with no compiler subprocess.
#include <stdio.h>
#include "cc.h"
int main(int argc,char **argv){
    if(argc!=2){fprintf(stderr,"Usage: native-c file.c\n");return 2;}
    FILE *file=fopen(argv[1],"rb");
    if(!file){perror(argv[1]);return 2;}
    char source[NATIVE_C_SOURCE_MAX+1];
    unsigned n=(unsigned)fread(source,1,sizeof source,file);
    int failure=ferror(file);
    if(fclose(file)||failure){fprintf(stderr,"Unable to read input\n");return 2;}
    NativeCResult result;
    if(!native_c_run(source,n,&result)){
        fprintf(stderr,"%s:%u: %s\n",argv[1],result.line,result.error);
        return 1;
    }
    if(result.output[0])puts(result.output);
    printf("Returned %d (%u steps)\n",(int)result.value,result.steps);
    return 0;
}
