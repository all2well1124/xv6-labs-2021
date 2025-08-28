// kernel/mmap.c
#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "sleeplock.h"   // 先于 file.h
#include "fs.h"          // 先于 file.h（为 NDIRECT, struct inode 等）
#include "file.h"

// 使用位常量以减少头文件耦合：
// PROT_READ=1, PROT_WRITE=2, MAP_SHARED=1, MAP_PRIVATE=2

// 申请一个空闲的 VMA 槽
static struct vma* vma_alloc(struct proc* p) {
  for (int i = 0; i < NVMA; i++) {
    if (!p->vmas[i].used) {
      p->vmas[i].used = 1;
      p->vmas[i].start = 0;
      p->vmas[i].end = 0;
      p->vmas[i].prot = 0;
      p->vmas[i].flags = 0;
      p->vmas[i].f = 0;
      p->vmas[i].offset = 0;
      return &p->vmas[i];
    }
  }
  return 0;
}

// 查找包含 va 的 VMA
static struct vma* vma_find(struct proc* p, uint64 va) {
  for (int i = 0; i < NVMA; i++) {
    if (p->vmas[i].used && va >= p->vmas[i].start && va < p->vmas[i].end)
      return &p->vmas[i];
  }
  return 0;
}

// 从 p->sz 往上找一段不与现有 VMA 冲突的空闲区间
static uint64 find_unmapped_area(struct proc* p, uint64 len) {
  uint64 addr = PGROUNDUP(p->sz);
  for (;;) {
    int overlap = 0;
    for (int i = 0; i < NVMA; i++) {
      if (!p->vmas[i].used) continue;
      uint64 s = p->vmas[i].start, e = p->vmas[i].end;
      if (!(addr + len <= s || addr >= e)) {
        addr = PGROUNDUP(e);
        overlap = 1;
        break;
      }
    }
    if (!overlap) break;
    if (addr + len >= TRAMPOLINE) return 0;
  }
  return addr;
}

// 将一页按需回写（仅 MAP_SHARED 时）
static void writeback_if_needed(struct vma* v, uint64 va_page, uint n) {
  if (!(v->flags & 1)) return; // MAP_SHARED=1
  if (!v->f || !v->f->ip) return;

  uint64 pa = walkaddr(myproc()->pagetable, va_page);
  if (pa == 0) return;

  begin_op();
  ilock(v->f->ip);
  uint off = v->offset + (va_page - v->start);
  writei(v->f->ip, 0, pa, off, n);
  iunlock(v->f->ip);
  end_op();
}

// 导出给 proc.c: 解除 [addr, addr+len) 映射；返回 0/-1
int
do_munmap(struct proc* p, uint64 addr, uint64 len) {
  if (len == 0 || (addr % PGSIZE) != 0) return -1;

  struct vma* v = vma_find(p, addr);
  if (!v) return -1;
  if (addr + len > v->end) return -1; // 本实验不会在中间打洞

  // 逐页：仅当该页已映射时才解除；MAP_SHARED 则先回写
  for (uint64 a = addr; a < addr + len; a += PGSIZE) {
    uint64 va_page = a;
    if (walkaddr(p->pagetable, va_page) != 0) {
      writeback_if_needed(v, va_page, PGSIZE);
      uvmunmap(p->pagetable, va_page, 1, 1); // 释放物理页
    }
  }

  // 裁剪/移除 VMA
  if (addr == v->start && addr + len == v->end) {
    if (v->f) fileclose(v->f);
    v->used = 0;
    v->start = v->end = 0;
    v->prot = v->flags = 0;
    v->offset = 0;
    v->f = 0;
  }
  else if (addr == v->start) {
    v->start += len;
    v->offset += len;
  }
  else if (addr + len == v->end) {
    v->end -= len;
  }
  else {
    return -1; // 不支持中间打洞
  }
  return 0;
}

// sys_mmap: 返回起始地址或 (uint64)-1
uint64
sys_mmap(void) {
  uint64 uaddr, length, offset;
  int prot, flags;
  int fd;
  struct file* f;
  struct proc* p = myproc();

  if (argaddr(0, &uaddr) < 0) return -1;
  if (argaddr(1, &length) < 0) return -1;
  if (argint(2, &prot) < 0) return -1;
  if (argint(3, &flags) < 0) return -1;
  if (argint(4, &fd) < 0) return -1;
  if (argaddr(5, &offset) < 0) return -1;

  // 题设简化：addr 必须为 0；offset 视为 0
  if (uaddr != 0) return -1;
  if (offset != 0) return -1;
  if (length == 0) return -1;

  // 允许的 prot/flags
  if (!((prot & 1) || (prot & 2))) return -1; // PROT_READ=1, PROT_WRITE=2
  if (!(flags == 1 || flags == 2)) return -1; // MAP_SHARED=1, MAP_PRIVATE=2

  // 从 fd 取文件对象
  if (fd < 0 || fd >= NOFILE) return -1;
  f = p->ofile[fd];
  if (f == 0) return -1;

  // 权限检查：
  // - 读取文件内容 => 需要可读（即使 PROT_READ 不设，懒装载也会 read 文件页）
  if (!f->readable) return -1;
  // - 共享写映射要求底层文件可写（RO 文件 + PROT_WRITE + MAP_SHARED 必须失败）
  if ((flags & 1) && (prot & 2) && !f->writable) return -1;

  length = PGROUNDUP(length);

  uint64 base = find_unmapped_area(p, length);
  if (base == 0) return -1;

  struct vma* v = vma_alloc(p);
  if (!v) return -1;

  v->start = base;
  v->end = base + length;
  v->prot = prot;
  v->flags = flags;
  v->offset = 0;
  v->f = filedup(f);   // 持有文件引用

  return base;
}

// sys_munmap: 成功 0，失败 -1
uint64
sys_munmap(void) {
  uint64 addr, length;
  if (argaddr(0, &addr) < 0) return -1;
  if (argaddr(1, &length) < 0) return -1;
  length = PGROUNDUP(length);
  return do_munmap(myproc(), addr, length);
}
