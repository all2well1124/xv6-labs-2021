// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void* pa_start, void* pa_end);

extern char end[]; // first address after kernel.
// defined by kernel.ld.

struct run {
  struct run* next;
};

struct {
  struct spinlock lock;
  struct run* freelist;
  // Reference count for each physical page (indexed by pa/PGSIZE).
  int refcnt[PHYSTOP / PGSIZE];
} kmem;

static inline int
pa2idx(uint64 pa)
{
  return pa / PGSIZE;
}

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  // refcnt[] default-initialized to 0
  freerange(end, (void*)PHYSTOP);
}

void
freerange(void* pa_start, void* pa_end)
{
  char* p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for (; p + PGSIZE <= (char*)pa_end; p += PGSIZE) {
    // When seeding the free list, set refcnt to 1 first; kfree() will
    // decrement it to 0 and actually put it on the freelist.
    kmem.refcnt[pa2idx((uint64)p)] = 1;
    kfree(p);
  }
}

// Increase the reference count of the page at physical address pa.
void
incref(uint64 pa)
{
  acquire(&kmem.lock);
  kmem.refcnt[pa2idx(pa)]++;
  release(&kmem.lock);
}

// Read the reference count of the page at physical address pa.
int
refcnt(uint64 pa)
{
  int r;
  acquire(&kmem.lock);
  r = kmem.refcnt[pa2idx(pa)];
  release(&kmem.lock);
  return r;
}

// Free the page of physical memory pointed at by v,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void* pa)
{
  struct run* r;

  if (((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  acquire(&kmem.lock);
  int c = --kmem.refcnt[pa2idx((uint64)pa)];
  if (c > 0) {
    // Still shared: don't actually free.
    release(&kmem.lock);
    return;
  }
  if (c < 0) {
    // Should never happen.
    release(&kmem.lock);
    panic("kfree: refcnt < 0");
  }
  release(&kmem.lock);

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run*)pa;

  acquire(&kmem.lock);
  r->next = kmem.freelist;
  kmem.freelist = r;
  release(&kmem.lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void*
kalloc(void)
{
  struct run* r;

  acquire(&kmem.lock);
  r = kmem.freelist;
  if (r)
    kmem.freelist = r->next;
  release(&kmem.lock);

  if (r) {
    // New page: set refcnt to 1
    acquire(&kmem.lock);
    kmem.refcnt[pa2idx((uint64)r)] = 1;
    release(&kmem.lock);
    memset((char*)r, 5, PGSIZE); // fill with junk
  }
  return (void*)r;
}
