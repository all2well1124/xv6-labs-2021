#ifndef COW_H
#define COW_H

// Software-defined PTE bit for Copy-on-Write.
// Use a bit not used by hardware (bit 8 is common in xv6 labs).
#ifndef PTE_COW
#define PTE_COW (1L << 8)
#endif

#endif // COW_H
