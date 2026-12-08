// PS Vita: read-only private file mappings, emulated by reading the file.
#pragma once
#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_PRIVATE 2
#define MAP_SHARED 1
#define MAP_FAILED ((void *)-1)
#ifdef __cplusplus
extern "C" {
#endif
static inline void *mmap(void *, size_t length, int, int, int fd, off_t offset) {
    void *block = malloc(length ? length : 1);
    if (!block) return MAP_FAILED;
    if (lseek(fd, offset, SEEK_SET) < 0) { free(block); return MAP_FAILED; }
    size_t done = 0;
    while (done < length) {
        ssize_t got = read(fd, (char *)block + done, length - done);
        if (got <= 0) { free(block); return MAP_FAILED; }
        done += (size_t)got;
    }
    return block;
}
static inline int munmap(void *address, size_t) { free(address); return 0; }
#ifdef __cplusplus
}
#endif
