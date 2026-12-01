#include "codec_runtime.c"

static uint read_u32(void){unsigned char b[4];if(fread(b,1,4,input_file)!=4)die("truncated job");return b[0]|(uint)b[1]<<8|(uint)b[2]<<16|(uint)b[3]<<24;}
static void decode_member(uint original,uint packed,uint method,int filter,int stride,uint expected_crc){
   if(original>0x7fffffff || packed>0x7fffffff || method>3)die("unsupported member size or method");
   long begin=ftell(input_file);if(begin<0)die("invalid input position");
   uint64_t output_begin=output_count;input_remaining=packed;
   if(method==0){
    if(original!=packed)die("stored length mismatch");
    unsigned char buf[16384];uint remaining=packed,crc=boa_crc_start();
    while(remaining){uint n=remaining>sizeof(buf)?sizeof(buf):remaining;if(fread(buf,1,n,input_file)!=n)die("truncated stored data");if(fwrite(buf,1,n,output_file)!=n)die("output error");output_count+=n;crc=boa_crc_update(crc,buf,n);remaining-=n;}
    M32(0x42f3c)=boa_crc_finish(crc);
   }else if(method==1||method==2){
    boa_decode_stream(1,2,method==2,original,filter,stride,progress);
   }else{
    if(original||packed)die("nonempty directory member");
    M32(0x42f3c)=0;
   }
   if(output_count-output_begin!=original)die("decoded length mismatch");
   if(M32(0x42f3c)!=expected_crc)die("decoded CRC mismatch");
   if(fseek(input_file,begin+packed,SEEK_SET))die("input seek failed");
}
#include "archive.c"
int boa_decoder_main(int argc,char **argv){
 if((argc==3 && !strcmp(argv[2],"--test")) || (argc==4 && !strcmp(argv[2],"--output"))) return decode_archive(argv[1],argc==4?argv[3]:NULL);
 if(argc==4 && !strcmp(argv[1],"--batch")){
  input_file=fopen(argv[2],"rb");if(!input_file)die("cannot open decode job");
  output_file=fopen(argv[3],"wb");if(!output_file)die("cannot open output");
  if(read_u32()!=0x31414f42)die("invalid decode job signature");
  uint memory=read_u32(),members=read_u32();initialize_model(memory);
  for(uint i=0;i<members;i++){
   uint original=read_u32(),packed=read_u32(),method=read_u32();
   int filter=(int)read_u32(),stride=(int)read_u32();uint expected_crc=read_u32();
   decode_member(original,packed,method,filter,stride,expected_crc);
  }
 }else{
  if(argc!=7){fprintf(stderr,"usage: boa-decoder ARCHIVE --test\n       boa-decoder ARCHIVE --output NEW_DIRECTORY\n       boa-decoder --batch JOB OUTPUT\n       boa-decoder PAYLOAD OUTPUT ORIGINAL_SIZE MEMORY_MB FILTER STRIDE\n");return 2;}
  input_file=fopen(argv[1],"rb");output_file=fopen(argv[2],"wb");if(!input_file||!output_file)die("open failed");
  fseek(input_file,0,SEEK_END);input_remaining=ftell(input_file);rewind(input_file);
  uint original=strtoul(argv[3],0,10);initialize_model(strtoul(argv[4],0,10));
  boa_decode_stream(1,2,0,original,atoi(argv[5]),atoi(argv[6]),progress);
  fprintf(stderr,"crc32=%08x\n",M32(0x42f3c));
 }
 fclose(input_file);if(fclose(output_file))die("write failed");return 0;
}

#ifndef BOA_COMBINED
int main(int argc, char **argv)
{
    return boa_decoder_main(argc, argv);
}
#endif
