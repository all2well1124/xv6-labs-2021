struct buf {
  int valid;   // has data been read from disk?
  int disk;    // does disk "own" buf?
  uint dev;
  uint blockno;
  struct sleeplock lock;
  uint refcnt;

  // 新增：用于近似 LRU 的时间戳（用 ticks）
  uint lastuse;

  struct buf *prev; // LRU cache list
  struct buf *next;
  uchar data[BSIZE];
};

