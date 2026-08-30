#ifndef LOG_H
#define LOG_H

#include "bio.h"

/* On-disk log location and sizing. Hardcoded for now; these will come from the
 * filesystem superblock once it exists. The log occupies LOGSIZE+1 blocks: a
 * header at LOG_START, then LOGSIZE data blocks. */
#define LOG_START   2  /* block number of the log header */
#define MAXOPBLOCKS 10 /* max blocks any single filesystem op writes */
#define LOGSIZE     30 /* max data blocks the on-disk log can hold */

void initlog(void);            /* configure the log and replay any crashed txn */
void begin_op(void);           /* open a filesystem transaction */
void end_op(void);             /* close it; the last open op triggers commit */
void log_write(struct buf *b); /* record that b belongs to the current txn */

#endif /* LOG_H */
