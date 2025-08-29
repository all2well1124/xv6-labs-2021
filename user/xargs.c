// user/xargs.c
#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/param.h"  // MAXARG
#include "user/user.h"

static int
isspace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

int
main(int argc, char *argv[])
{
  if(argc < 2){
    // 没有命令可执行，直接返回
    exit(0);
  }

  // 预置命令和其固定参数（argv[1..argc-1]）
  char *args[MAXARG];
  int fixed = 0;
  for(int i = 1; i < argc; i++){
    args[fixed++] = argv[i];
  }

  char buf[1024];
  int n = 0; // 当前缓冲区有效字节数

  // 按字符读取 stdin
  char c;
  while(read(0, &c, 1) == 1){
    if(c == '\n'){
      // 处理一整行
      buf[n] = 0;

      // 解析本行的 tokens（按空白切分）
      int idx = 0;
      int total = fixed; // 当前行 + 固定参数的总参数个数
      while(buf[idx]){
        while(buf[idx] && isspace(buf[idx])) idx++;
        if(!buf[idx]) break;
        if(total >= MAXARG-1){
          fprintf(2, "xargs: too many args\n");
          exit(1);
        }
        args[total++] = &buf[idx];
        while(buf[idx] && !isspace(buf[idx])) idx++;
        if(buf[idx]){
          buf[idx] = 0; // 以 '\0' 结束该 token
          idx++;
        }
      }
      args[total] = 0;

      // fork + exec
      int pid = fork();
      if(pid < 0){
        fprintf(2, "xargs: fork failed\n");
        exit(1);
      }
      if(pid == 0){
        exec(args[0], args);
        fprintf(2, "xargs: exec failed\n");
        exit(1);
      } else {
        wait(0);
      }

      // 重置缓冲，开始下一行
      n = 0;
    } else {
      if(n + 1 >= sizeof(buf)){
        fprintf(2, "xargs: input line too long\n");
        exit(1);
      }
      buf[n++] = c;
    }
  }

  // 若最后一行不以换行结尾，这里可以选择处理一次（可选）。
  if(n > 0){
    buf[n] = 0;
    int idx = 0;
    int total = fixed;
    while(buf[idx]){
      while(buf[idx] && isspace(buf[idx])) idx++;
      if(!buf[idx]) break;
      if(total >= MAXARG-1){
        fprintf(2, "xargs: too many args\n");
        exit(1);
      }
      args[total++] = &buf[idx];
      while(buf[idx] && !isspace(buf[idx])) idx++;
      if(buf[idx]){
        buf[idx] = 0;
        idx++;
      }
    }
    args[total] = 0;

    int pid = fork();
    if(pid == 0){
      exec(args[0], args);
      fprintf(2, "xargs: exec failed\n");
      exit(1);
    } else if(pid > 0){
      wait(0);
    } else {
      fprintf(2, "xargs: fork failed\n");
      exit(1);
    }
  }

  exit(0);
}

