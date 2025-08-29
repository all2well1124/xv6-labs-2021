// user/pingpong.c
#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int
main(void)
{
  int p2c[2]; // parent -> child
  int c2p[2]; // child -> parent
  if(pipe(p2c) < 0 || pipe(c2p) < 0){
    fprintf(2, "pingpong: pipe failed\n");
    exit(1);
  }

  int pid = fork();
  if(pid < 0){
    fprintf(2, "pingpong: fork failed\n");
    exit(1);
  }

  if(pid == 0){
    // child: read ping, print, write pong
    close(p2c[1]); // close write end (parent->child)
    close(c2p[0]); // close read end  (child->parent)

    char byte;
    if(read(p2c[0], &byte, 1) != 1){
      fprintf(2, "pingpong: child read failed\n");
      exit(1);
    }
    printf("%d: received ping\n", getpid());

    if(write(c2p[1], &byte, 1) != 1){
      fprintf(2, "pingpong: child write failed\n");
      exit(1);
    }

    close(p2c[0]);
    close(c2p[1]);
    exit(0);
  } else {
    // parent: write ping, read pong
    close(p2c[0]); // close read end
    close(c2p[1]); // close write end

    char byte = 'x';
    if(write(p2c[1], &byte, 1) != 1){
      fprintf(2, "pingpong: parent write failed\n");
      exit(1);
    }

    if(read(c2p[0], &byte, 1) != 1){
      fprintf(2, "pingpong: parent read failed\n");
      exit(1);
    }
    printf("%d: received pong\n", getpid());

    close(p2c[1]);
    close(c2p[0]);
    wait(0);
    exit(0);
  }
}

