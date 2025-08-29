// user/find.c
#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fs.h"
#include "user/user.h"
#include "kernel/fcntl.h"

// 从路径中取出最后一段文件名（仿照 user/ls.c 的写法）
static char*
fmtname(char *path)
{
  static char buf[DIRSIZ+1];
  char *p;

  // 找到最后一个 '/'
  for(p = path + strlen(path); p >= path && *p != '/'; p--) ;
  p++;

  // 名字长度 < DIRSIZ，拷贝到固定缓冲区里补零
  if(strlen(p) >= DIRSIZ)
    return p;
  memmove(buf, p, strlen(p));
  buf[strlen(p)] = 0;
  return buf;
}

static void
find(char *path, char *name)
{
  int fd;
  struct stat st;

  if((fd = open(path, 0)) < 0){
    fprintf(2, "find: cannot open %s\n", path);
    return;
  }
  if(fstat(fd, &st) < 0){
    fprintf(2, "find: cannot stat %s\n", path);
    close(fd);
    return;
  }

  if(st.type == T_FILE){
    if(strcmp(fmtname(path), name) == 0){
      printf("%s\n", path);
    }
  } else if(st.type == T_DIR){
    char buf[512], *p;
    struct dirent de;

    // 预留 "/name" 空间
    if(strlen(path) + 1 + DIRSIZ + 1 > sizeof(buf)){
      fprintf(2, "find: path too long\n");
      close(fd);
      return;
    }

    strcpy(buf, path);
    p = buf + strlen(buf);
    *p++ = '/';

    while(read(fd, &de, sizeof(de)) == sizeof(de)){
      if(de.inum == 0) continue;

      // 复制目录项名字并补零
      memmove(p, de.name, DIRSIZ);
      p[DIRSIZ] = 0;

      // 跳过 "." 和 ".."
      if(strcmp(p, ".") == 0 || strcmp(p, "..") == 0)
        continue;

      find(buf, name);
    }
  }

  close(fd);
}

int
main(int argc, char *argv[])
{
  if(argc != 3){
    fprintf(2, "usage: find <path> <name>\n");
    exit(1);
  }
  find(argv[1], argv[2]);
  exit(0);
}

