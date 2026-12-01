#ifndef BOA_CODEC_RUNTIME_INCLUDED
#define BOA_CODEC_RUNTIME_INCLUDED
/* Shared recovered model and runtime; included by the two CLI programs. */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <stdarg.h>
#include "model_layout.h"
typedef unsigned char undefined,undefined1,byte;
typedef unsigned short undefined2,ushort;
typedef unsigned int undefined4,uint;
typedef unsigned long long ulonglong;
typedef long long longlong;
typedef void code();
typedef unsigned char *pointer;
#define M32(a) (*(uint32_t*)(a))
#define M8(a) (*(uint8_t*)(a))
static FILE *input_file,*output_file;
static unsigned long input_remaining;
static uint64_t output_count;
static void die(const char *message){fprintf(stderr,"%s\n",message);exit(1);}
static void progress(int done,int total){(void)done;(void)total;}
static int FUN_0000c7fc(uint ignored){(void)ignored;if(input_remaining==0)return -1;input_remaining--;return fgetc(input_file);}
static uint FUN_00010678(uint size){void *p=calloc(1,size);if(!p)die("out of memory");return (uint)p;}
static void FUN_00010db8(void *dst,int c,uint n){memset(dst,c,n);}
static void FUN_00010df8(void *dst,const void *src,uint n){memmove(dst,src,n);}
static uint FUN_0000cb90(const void *ptr,uint size,uint n,uint ignored){(void)ignored;uint written=fwrite(ptr,size,n,output_file);output_count+=(uint64_t)size*written;return written;}
static void FUN_0000bf84(int status){exit(status);}
static int FUN_0000c754(const char *fmt,...){va_list ap;va_start(ap,fmt);int r=vfprintf(stderr,fmt,ap);va_end(ap);return r;}
#include "initial_data.h"
static uint arithmetic_bit(void){uint bit=(M32(0x1a628)>>M32(0x1a624))&1;if((int)--M32(0x1a624)<0){M32(0x1a628)=FUN_0000c7fc(0);M32(0x1a624)=7;}return bit;}
static void boa_range_init(uint ignored){M32(0x1a620)=ignored;M32(0x1a624)=7;M32(0x1a628)=FUN_0000c7fc(0);M32(0x1a638)=65536;M32(0x1a634)=0;for(int i=0;i<16;i++)M32(0x1a634)=M32(0x1a634)*2+arithmetic_bit();}
static uint boa_range_target(uint total){if(!total||total>16384)die("invalid arithmetic total");return ((M32(0x1a634)+1)*total-1)/M32(0x1a638);}
static void boa_range_update(uint low,uint high,uint total){if(!total||total>16384||low>=high||high>total)die("invalid interval");uint offset=low*M32(0x1a638)/total;uint codevalue=M32(0x1a634)-offset;uint width=high*M32(0x1a638)/total-offset;if(!width)die("empty interval");M32(0x1a640)++;while(width<=32768){width*=2;codevalue=codevalue*2+arithmetic_bit();}M32(0x1a638)=width;M32(0x1a634)=codevalue&65535;}
#include "model_prototypes.h"
#include "model_generated.c"

static void initialize_model(uint memory){
 if(memory<1||memory>15)die("memory must be 1..15");
 void *area=mmap((void*)0x18000,0x30000,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
 if(area==MAP_FAILED){perror("mmap state");exit(1);}
 memcpy((void*)0x18c00,initial_data,sizeof(initial_data));
 if(boa_model_allocate(memory<<20))die("model initialization failed");
}

#endif
