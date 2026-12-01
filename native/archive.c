/* Native BOA 0.58b container reader. Included by decoder.c. */
#include <errno.h>
#include <limits.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <iconv.h>

static char stage_path[PATH_MAX];

/* Only walks our private staging tree; never follows symbolic links. */
static void remove_stage_tree(const char *path) {
 DIR *dir=opendir(path);
 if(!dir)return;
 struct dirent *entry;
 while((entry=readdir(dir))) {
  if(!strcmp(entry->d_name,".")||!strcmp(entry->d_name,".."))continue;
  char child[PATH_MAX];struct stat st;
  if(snprintf(child,sizeof(child),"%s/%s",path,entry->d_name)>=(int)sizeof(child))continue;
  if(lstat(child,&st))continue;
  if(S_ISDIR(st.st_mode))remove_stage_tree(child);else unlink(child);
 }
 closedir(dir);rmdir(path);
}
static void cleanup_stage(void){if(stage_path[0])remove_stage_tree(stage_path);}
static unsigned read_byte(void){int c=fgetc(input_file);if(c==EOF)die("truncated archive");return (unsigned)c;}
static int read_i16(void){unsigned lo=read_byte();return (int16_t)(lo|(read_byte()<<8));}

static void member_name(char *dst,size_t capacity,const char *raw) {
 char utf8[1025];char *in=(char*)raw,*out=utf8;
 size_t left=strlen(raw),room=sizeof(utf8)-1;
 iconv_t cd=iconv_open("UTF-8","CP437");
 if(cd==(iconv_t)-1)die("CP437 conversion unavailable");
 if(iconv(cd,&in,&left,&out,&room)==(size_t)-1)die("invalid member name");
 *out=0;iconv_close(cd);
 for(char *p=utf8;*p;p++)if(*p=='\\')*p='/';
 if(utf8[0]=='/'||strchr(utf8,':'))die("unsafe archive path");
 dst[0]=0;char *save,*part=strtok_r(utf8,"/",&save);
 while(part) {
  if(!strcmp(part,".."))die("unsafe archive path");
  if(strcmp(part,".")) {
   if(strlen(dst)+strlen(part)+2>capacity)die("member path too long");
   if(*dst)strcat(dst,"/");strcat(dst,part);
  }
  part=strtok_r(NULL,"/",&save);
 }
 if(!*dst)die("empty member path");
}
static void make_directories(char *path,int include_last) {
 if(!*path)die("empty directory path");
 for(char *p=path+1;;p++) {
  if(*p!='/'&&*p)continue;
  char saved=*p;
  if(saved||include_last) {
   *p=0;
   if(mkdir(path,0700)&&errno!=EEXIST)die("cannot create directory");
   struct stat st;if(lstat(path,&st)||!S_ISDIR(st.st_mode))die("output path is not a directory");
   *p=saved;
  }
  if(!saved)break;
 }
}
static int decode_archive(const char *archive,const char *destination) {
 input_file=fopen(archive,"rb");if(!input_file)die("cannot open archive");
 if(fseek(input_file,0,SEEK_END))die("cannot seek archive");
 long archive_size=ftell(input_file);if(archive_size<8)die("invalid archive size");rewind(input_file);
 const unsigned char magic[5]={'B','O','A',0,0x3a};
 for(unsigned i=0;i<sizeof(magic);i++)if(read_byte()!=magic[i])die("not a BOA 0.58b archive");
 unsigned solid=read_byte(),memory=read_byte();initialize_model(memory);
 if(destination) {
  struct stat st;if(!lstat(destination,&st)||errno!=ENOENT)die("output directory must not already exist");
  /* Stage beside the destination, so publishing is one atomic rename. */
  char parent[PATH_MAX];
  if(strlen(destination)>=sizeof(parent))die("output path too long");
  strcpy(parent,destination);char *slash=strrchr(parent,'/');
  if(slash){if(slash==parent)slash[1]=0;else *slash=0;}else strcpy(parent,".");
  make_directories(parent,1);
  if(snprintf(stage_path,sizeof(stage_path),"%s/.boa-stage-XXXXXX",parent)>=(int)sizeof(stage_path))die("output path too long");
  if(!mkdtemp(stage_path)){stage_path[0]=0;die("cannot create staging directory");}
  atexit(cleanup_stage);
 }
 char **names=NULL;size_t count=0;uint64_t total=0;
 for(;;) {
  unsigned first=read_byte();if(!first)break;
  char raw[257];size_t len=0;raw[len++]=(char)first;
  for(;;) {unsigned c=read_byte();if(!c)break;if(len==256)die("overlong filename");raw[len++]=(char)c;}raw[len]=0;
  uint timestamp=read_u32();unsigned flags=read_byte();
  int filter=0,stride=1;if(flags&0x80)filter=read_i16();if(flags&0x40)stride=read_i16();
  uint original=read_u32(),packed=read_u32(),crc=read_u32();
  unsigned attributes=read_byte();if(attributes<2)die("invalid attribute block");
  unsigned kind=read_byte();if(kind==0&&attributes<3)die("truncated DOS attributes");
  for(unsigned i=2;i<attributes;i++)read_byte();
  long payload=ftell(input_file);
  if(payload<0||packed>(uint)(archive_size-payload))die("truncated member payload");
  if(filter<0||stride<1)die("invalid preprocessing parameters");
  char name[1025];member_name(name,sizeof(name),raw);
  for(size_t i=0;i<count;i++)if(!strcasecmp(name,names[i]))die("duplicate output path");
  char **grown=realloc(names,(count+1)*sizeof(*names));if(!grown)die("out of memory");names=grown;
  names[count]=strdup(name);if(!names[count])die("out of memory");count++;
  char target[PATH_MAX];unsigned method=flags&0x3f;
  if(destination) {
   if(snprintf(target,sizeof(target),"%s/%s",stage_path,name)>=(int)sizeof(target))die("output path too long");
   make_directories(target,method==3);
   output_file=method==3?fopen("/dev/null","wb"):fopen(target,"wbx");
  }else output_file=fopen("/dev/null","wb");
  if(!output_file)die("cannot create output file");
  decode_member(original,packed,method,filter,stride,crc);
  if(fclose(output_file))die("output write failed");output_file=NULL;
  if(destination&&method!=3) {
   struct timespec times[2]={{(time_t)timestamp,0},{(time_t)timestamp,0}};
   if(utimensat(AT_FDCWD,target,times,0))die("cannot restore timestamp");
  }
  total+=original;
 }
 long trailing=archive_size-ftell(input_file);fclose(input_file);
 if(destination) {
  if(renameat2(AT_FDCWD,stage_path,AT_FDCWD,destination,RENAME_NOREPLACE))die("cannot publish output directory");
  stage_path[0]=0;
 }
 for(size_t i=0;i<count;i++)free(names[i]);free(names);
 printf("{\"members\":%zu,\"bytes\":%llu,\"crc_verified\":true,\"solid\":%s,\"trailing_bytes\":%ld}\n",count,(unsigned long long)total,solid?"true":"false",trailing);
 return 0;
}
