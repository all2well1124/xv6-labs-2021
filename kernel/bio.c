// Buffer cache.
//
// The buffer cache is a linked list of buf structures holding
// cached copies of disk block contents.  Caching disk blocks
// in memory reduces the number of disk reads and also provides
// a synchronization point for disk blocks used by multiple processes.
//
// Interface:
// * To get a buffer for a particular disk block, call bread.
// * After changing buffer data, call bwrite to write it to disk.
// * When done with the buffer, call brelse.
// * Do not use the buffer after calling brelse.
// * Only one process at a time can use a buffer,
//     so do not keep them longer than necessary.

// kernel/bio.c  —— 任务二完整实现：hash buckets + per-bucket lock + 时间戳淘汰
#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "buf.h"

// -------- 配置：桶的数量（质数更不易冲突，官方也推荐 13）--------
#define NBUCKET 13

// 简单哈希：按 (dev + blockno) 分桶
static inline int
bucket_idx(uint dev, uint blockno) {
  return (dev + blockno) % NBUCKET;
}

// 外部时间源（来自 trap.c）
extern uint ticks;
extern struct spinlock tickslock;

// 每个桶：一个自旋锁 + 桶内双向链表（用 buf 自带的 prev/next 组织）
struct bcache_bucket {
  struct spinlock lock; // 锁名以 "bcache.bucket" 开头
  struct buf head;      // 哑元头结点，head.next 为桶内“最前”
};

// 整体 bcache：
//  - eviction_lock：仅在“未命中时选择牺牲块（淘汰）”这段串行化，其他路径不碰它
//  - buckets[]：NBUCKET 个桶
//  - buf[]：固定数量的缓存块对象池
struct {
  struct spinlock eviction_lock;          // 锁名以 "bcache" 开头
  struct bcache_bucket buckets[NBUCKET];
  struct buf buf[NBUF];
} bcache;

// ---- 桶内链表操作（需在持有对应 bucket.lock 的前提下调用）----
static inline void
blist_insert_after(struct buf* pos, struct buf* b) {
  b->next = pos->next;
  b->prev = pos;
  pos->next->prev = b;
  pos->next = b;
}

static inline void
blist_remove(struct buf* b) {
  b->next->prev = b->prev;
  b->prev->next = b->next;
}

// 初始化
void
binit(void)
{
  // 初始化全局淘汰锁
  initlock(&bcache.eviction_lock, "bcache.eviction");

  // 初始化每个桶
  for (int i = 0; i < NBUCKET; i++) {
    initlock(&bcache.buckets[i].lock, "bcache.bucket");
    // 桶内哑元环链
    bcache.buckets[i].head.next = &bcache.buckets[i].head;
    bcache.buckets[i].head.prev = &bcache.buckets[i].head;
  }

  // 初始化所有 buf；先均匀分配到各桶（便于管理）
  for (int i = 0; i < NBUF; i++) {
    struct buf* b = &bcache.buf[i];
    b->valid = 0;
    b->disk = 0;
    b->dev = 0xffffffff;  // 标为无效
    b->blockno = 0xffffffff;
    b->refcnt = 0;
    b->lastuse = 0;
    initsleeplock(&b->lock, "buffer");

    int bi = i % NBUCKET;
    acquire(&bcache.buckets[bi].lock);
    blist_insert_after(&bcache.buckets[bi].head, b);
    release(&bcache.buckets[bi].lock);
  }
}

// 在某个桶里查找 (dev, blockno)，需要已持有该桶的锁
static struct buf*
lookup_in_bucket(struct bcache_bucket* bk, uint dev, uint blockno)
{
  for (struct buf* b = bk->head.next; b != &bk->head; b = b->next) {
    if (b->dev == dev && b->blockno == blockno) {
      return b;
    }
  }
  return 0;
}

// 在指定桶内寻找一个“空闲候选”（refcnt==0），挑 lastuse 最小（最久未用）者
// 需要已持有该桶的锁
static struct buf*
pick_victim_in_bucket(struct bcache_bucket* bk)
{
  struct buf* victim = 0;
  uint best = 0xffffffff;
  for (struct buf* b = bk->head.prev; b != &bk->head; b = b->prev) { // 从尾往前也行
    if (b->refcnt == 0 && b->lastuse <= best) {
      best = b->lastuse;
      victim = b;
    }
  }
  return victim;
}

// 全局挑一个 victim（序列化淘汰路径）。只在本桶找不到空闲候选时调用。
// 为避免复杂的全局并发，这里**先**拿全局 eviction_lock，然后逐桶短暂加锁扫描。
// 返回时**不持有**任何桶锁，但返回一个“当前看起来空闲”的 b（可能已被别人抢走，
// 调用者要在拿到目标/原桶锁后再次校验 refcnt==0）。
static struct buf*
pick_victim_globally(int* victim_bucket_index)
{
  acquire(&bcache.eviction_lock);
  struct buf* victim = 0;
  uint best = 0xffffffff;
  int idx = -1;

  for (int i = 0; i < NBUCKET; i++) {
    acquire(&bcache.buckets[i].lock);
    struct buf* cand = pick_victim_in_bucket(&bcache.buckets[i]);
    if (cand && cand->lastuse <= best) {
      best = cand->lastuse;
      victim = cand;
      idx = i;
    }
    release(&bcache.buckets[i].lock);
  }
  // 先不释放 eviction_lock；让调用者在完成“搬桶/占用”后再放
  *victim_bucket_index = idx;
  return victim; // 可能为 NULL
}

// bget：返回**已持有睡眠锁**的 buf（与原语义一致）
static struct buf*
bget(uint dev, uint blockno)
{
  int i = bucket_idx(dev, blockno);
  struct bcache_bucket* bk = &bcache.buckets[i];
  struct buf* b;

  // 1) 先在目标桶内查找命中
  acquire(&bk->lock);
  b = lookup_in_bucket(bk, dev, blockno);
  if (b) {
    b->refcnt++;
    release(&bk->lock);
    acquiresleep(&b->lock);
    return b;
  }

  // 2) 未命中：先尝试在**本桶**找空闲 victim
  b = pick_victim_in_bucket(bk);
  if (b) {
    // 重新占用这个 buf：不需要换桶
    // 注意：此时 b->refcnt==0（在持桶锁下）
    blist_remove(b);                    // 先从桶内链表脱链
    b->dev = dev;
    b->blockno = blockno;
    b->valid = 0;
    b->refcnt = 1;
    // 头插回桶（可选；不影响正确性）
    blist_insert_after(&bk->head, b);
    release(&bk->lock);
    acquiresleep(&b->lock);
    return b;
  }
  release(&bk->lock);

  // 3) 本桶也没空闲：走**全局串行淘汰**路径（降低实现复杂度，官方允许）
  int vbi = -1;
  b = pick_victim_globally(&vbi); // 持有 eviction_lock，尚未持有任一桶锁
  if (b == 0) {
    // 无可用 buf
    release(&bcache.eviction_lock);
    panic("bget: no buffers");
  }

  // 可能需要把 victim 从旧桶搬到目标桶。为避免死锁，按桶索引递增顺序加锁。
  int a = vbi;
  int d = i;
  if (a == d) {
    acquire(&bcache.buckets[a].lock);
  }
  else if (a < d) {
    acquire(&bcache.buckets[a].lock);
    acquire(&bcache.buckets[d].lock);
  }
  else {
    acquire(&bcache.buckets[d].lock);
    acquire(&bcache.buckets[a].lock);
  }

  // 竞态再校验：victim 仍空闲吗？
  if (b->refcnt != 0) {
    if (a == d) {
      release(&bcache.buckets[a].lock);
    }
    else {
      release(&bcache.buckets[a].lock);
      release(&bcache.buckets[d].lock);
    }
    release(&bcache.eviction_lock);
    // 重试一次（递归/循环皆可）。为简单起见，直接递归：
    return bget(dev, blockno);
  }

  // 从旧桶脱链、更新身份、插入新桶
  blist_remove(b);
  b->dev = dev;
  b->blockno = blockno;
  b->valid = 0;
  b->refcnt = 1;
  blist_insert_after(&bcache.buckets[i].head, b);

  // 释放桶锁 & 全局淘汰锁
  if (a == d) {
    release(&bcache.buckets[a].lock);
  }
  else {
    release(&bcache.buckets[a].lock);
    release(&bcache.buckets[d].lock);
  }
  release(&bcache.eviction_lock);

  acquiresleep(&b->lock);
  return b;
}

// 返回已上锁的 buf；若无效则从磁盘读入
struct buf*
  bread(uint dev, uint blockno)
{
  struct buf* b = bget(dev, blockno);
  if (!b->valid) {
    virtio_disk_rw(b, 0);
    b->valid = 1;
  }
  return b;
}

// 写回磁盘：必须持有 b 的睡眠锁
void
bwrite(struct buf* b)
{
  if (!holdingsleep(&b->lock))
    panic("bwrite");
  virtio_disk_rw(b, 1);
}

// 释放 buf：只更新 refcnt 与 lastuse（不再操作全局 LRU）
void
brelse(struct buf* b)
{
  if (!holdingsleep(&b->lock))
    panic("brelse");

  releasesleep(&b->lock);

  int i = bucket_idx(b->dev, b->blockno);
  struct bcache_bucket* bk = &bcache.buckets[i];

  // 更新时间戳需要读取 ticks（受 tickslock 保护）
  acquire(&bk->lock);
  acquire(&tickslock);
  b->lastuse = ticks;
  release(&tickslock);

  if (b->refcnt <= 0)
    panic("brelse: ref underflow");
  b->refcnt--;
  release(&bk->lock);
}

// pin/unpin：改为按桶加锁（不再用全局 bcache.lock）
void
bpin(struct buf* b)
{
  int i = bucket_idx(b->dev, b->blockno);
  acquire(&bcache.buckets[i].lock);
  b->refcnt++;
  release(&bcache.buckets[i].lock);
}

void
bunpin(struct buf* b)
{
  int i = bucket_idx(b->dev, b->blockno);
  acquire(&bcache.buckets[i].lock);
  b->refcnt--;
  release(&bcache.buckets[i].lock);
}

