/* One-shot metadata census of shader caches; no shader files are read or removed. */
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
static uint64_t files,bytes;
static void walk(const char *path,unsigned depth)
{
 struct stat st;
 if(lstat(path,&st)){perror(path);return;}
 if(S_ISREG(st.st_mode)){files++;bytes+=(uint64_t)st.st_size;return;}
 if(!S_ISDIR(st.st_mode)||depth>6)return;
 DIR *dir=opendir(path);if(!dir){perror(path);return;}
 struct dirent *entry;
 while((entry=readdir(dir))){
  if(!strcmp(entry->d_name,".")||!strcmp(entry->d_name,".."))continue;
  char child[1024];int n=snprintf(child,sizeof(child),"%s/%s",path,entry->d_name);
  if(n>0&&(size_t)n<sizeof(child))walk(child,depth+1);
 }
 closedir(dir);
}
int main(void)
{
 const char *paths[]={"/private/var/db/m2v-fn","/private/var/db/m2v-fn/u501","/private/var/tmp/m2v-fn-u501"};
 for(unsigned i=0;i<sizeof(paths)/sizeof(paths[0]);i++){
  struct stat st;files=bytes=0;
  if(lstat(paths[i],&st)){perror(paths[i]);continue;}
  walk(paths[i],0);
  printf("cache=%s uid=%u mode=%o files=%llu bytes=%llu mtime=%lld\n",paths[i],st.st_uid,st.st_mode&07777,(unsigned long long)files,(unsigned long long)bytes,(long long)st.st_mtime);
 }
 return 0;
}
