// user/primes.c
#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

static void
sieve(int left[2])
{
  // left: 上游管道
  close(left[1]); // 只读

  int prime;
  if (read(left[0], &prime, sizeof(prime)) != sizeof(prime)) {
    // 没有数据，直接结束
    close(left[0]);
    exit(0);
  }

  printf("prime %d\n", prime);

  int right[2];
  if (pipe(right) < 0) {
    fprintf(2, "primes: pipe failed\n");
    close(left[0]);
    exit(1);
  }

  int pid = fork();
  if (pid < 0) {
    fprintf(2, "primes: fork failed\n");
    close(left[0]);
    close(right[0]);
    close(right[1]);
    exit(1);
  }

  if (pid == 0) {
    // 子进程：递归处理下游
    close(right[1]);      // 子只读 right[0]
    // 递归调用前，把 right 塞到参数里
    int next[2] = { right[0], right[1] }; // right[1] 已关闭，不影响
    sieve(next);
    // 不会执行到这里
  }
  else {
    // 父进程：过滤后写入右侧
    close(right[0]);      // 父只写 right[1]
    int x;
    while (read(left[0], &x, sizeof(x)) == sizeof(x)) {
      if (x % prime != 0) {
        if (write(right[1], &x, sizeof(x)) != sizeof(x)) {
          fprintf(2, "primes: write failed\n");
          break;
        }
      }
    }
    close(left[0]);
    close(right[1]);
    wait(0); // 等待所有后代退出
    exit(0);
  }
}

int
main(void)
{
  int p[2];
  if (pipe(p) < 0) {
    fprintf(2, "primes: pipe failed\n");
    exit(1);
  }

  int pid = fork();
  if (pid < 0) {
    fprintf(2, "primes: fork failed\n");
    close(p[0]); close(p[1]);
    exit(1);
  }

  if (pid == 0) {
    // 子进程：启动筛选
    sieve(p);
    // 不会返回
  }
  else {
    // 父进程：产生 2..35
    close(p[0]); // 只写
    for (int i = 2; i <= 35; i++) {
      if (write(p[1], &i, sizeof(i)) != sizeof(i)) {
        fprintf(2, "primes: write failed\n");
        break;
      }
    }
    close(p[1]);
    wait(0);
  }
  exit(0);
}

