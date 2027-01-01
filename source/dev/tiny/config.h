#pragma once
#define CONFIG_TCC_STATIC
#define CONFIG_TCCBOOT
#define TCC_VERSION "0.9.27"
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <limits.h>
typedef int FILE;
typedef long ssize_t,off_t,time_t;
typedef int jmp_buf[1];
struct tm {int tm_mon,tm_mday,tm_year,tm_hour,tm_min,tm_sec;};
#define assert(c) do{if(!(c))abort();}while(0)
#define setjmp(b) 0
#define longjmp(b,v) abort()
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 2
#define O_TRUNC 4
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define stderr ((FILE*)2)
#define stdout ((FILE*)1)
#define stdin ((FILE*)3)
static int errno;
extern char **environ;
#define EOF -1
#define ENOENT 2
#define isfinite(x) 0
#define isnan(x) 0
#define isinf(x) 0
// Parse-only declarations for output-file code discarded at link time.
int fputc(int,FILE*),unlink(const char*),fclose(FILE*);
size_t fwrite(const void*,size_t,size_t,FILE*);
FILE *fdopen(int,const char*);
int mprotect(void*,size_t,int),printf(const char*,...),fflush(FILE*),fprintf(FILE*,const char*,...),fputs(const char*,FILE*),sscanf(const char*,const char*,...);
int lseek(int,long,int),close(int),open(const char*,int,...),read(int,void*,size_t),atoi(const char*);
long strtol(const char*,char**,int);
unsigned long strtoul(const char*,char**,int);
char *getcwd(char*,size_t);
time_t time(time_t*);
void qsort(void*,size_t,size_t,int(*)(const void*,const void*));
void *malloc(size_t),*realloc(void*,size_t),*memcpy(void*,const void*,size_t),*memset(void*,int,size_t),*memmove(void*,const void*,size_t);
void free(void*);
size_t strlen(const char*);
char *strchr(const char*,int),*strrchr(const char*,int),*strcpy(char*,const char*),*strcat(char*,const char*),*strstr(const char*,const char*),*strerror(int),*getenv(const char*);
int strcmp(const char*,const char*),strncmp(const char*,const char*,size_t),memcmp(const void*,const void*,size_t);
int snprintf(char*,size_t,const char*,...),vsnprintf(char*,size_t,const char*,va_list),sprintf(char*,const char*,...);
void abort(void) __attribute__((noreturn));
void exit(int) __attribute__((noreturn));
struct tm *localtime(time_t*);
long long strtoll(const char*,char**,int);
unsigned long long strtoull(const char*,char**,int);
double strtod(const char*,char**);
double ldexp(double,int);
long double ldexpl(long double,int);
