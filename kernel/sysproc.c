#include "types.h"
#include "riscv.h"
#include "param.h"
#include "defs.h"
#include "date.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"

uint64
sys_exit(void)
{
  int n;
  if(argint(0, &n) < 0)
    return -1;
  exit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return fork();
}

uint64
sys_wait(void)
{
  uint64 p;
  if(argaddr(0, &p) < 0)
    return -1;
  return wait(p);
}

uint64
sys_sbrk(void)
{
  int addr;
  int n;

  if(argint(0, &n) < 0)
    return -1;
  
  addr = myproc()->sz;
  if(growproc(n) < 0)
    return -1;
  return addr;
}

uint64
sys_sleep(void)
{
  int n;
  uint ticks0;


  if(argint(0, &n) < 0)
    return -1;
  acquire(&tickslock);
  ticks0 = ticks;
  while(ticks - ticks0 < n){
    if(myproc()->killed){
      release(&tickslock);
      return -1;
    }
    sleep(&ticks, &tickslock);
  }
  release(&tickslock);
  return 0;
}


#ifdef LAB_PGTBL
int
sys_pgaccess(void)
{
  // lab pgtbl: your code here.
  uint64 start_va;
  int page_count;
  uint64 result_va;

  if(argaddr(0, &start_va) < 0 ||
     argint(1, &page_count) < 0 ||
     argaddr(2, &result_va) < 0)
    return -1;

  // 限制最大检查页数，防止缓冲区溢出
  if(page_count > 64 || page_count <= 0)
    return -1;

  struct proc *p = myproc();
  uint64 bitmask = 0;
  pte_t *pte;

  // 检查每个页面的访问位
  for(int i = 0; i < page_count; i++){
    uint64 va = start_va + i * PGSIZE;

    // 获取PTE
    if((pte = walk(p->pagetable, va, 0)) == 0)
      continue;  // 跳过无效页面

    // 检查访问位
    if(*pte & PTE_A){
      bitmask |= (1 << i);  // 设置对应位
      *pte &= ~PTE_A;       // 清除访问位
    }
  }

  // 将结果复制回用户空间
  if(copyout(p->pagetable, result_va, (char*)&bitmask, sizeof(bitmask)) < 0)
    return -1;

  return 0;
}
#endif

uint64
sys_kill(void)
{
  int pid;

  if(argint(0, &pid) < 0)
    return -1;
  return kill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}
