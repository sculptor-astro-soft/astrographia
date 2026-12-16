/* Windows no tiene mmap: mmap() falla siempre y el código lee el archivo entero (ver sas_compat.h). */
#ifndef SAS_WINSTUB_MMAN_H
#define SAS_WINSTUB_MMAN_H
#include <stddef.h>
#include <sys/types.h>
#define PROT_READ   1
#define PROT_WRITE  2
#define MAP_SHARED  1
#define MAP_PRIVATE 2
#define MAP_FAILED  ((void *)-1)
static inline void *sas_mmap(void *a, size_t len, int prot, int fl, int fd, off_t off)
{ (void)a; (void)len; (void)prot; (void)fl; (void)fd; (void)off; return MAP_FAILED; }
static inline int sas_munmap(void *a, size_t len) { (void)a; (void)len; return 0; }
#define mmap   sas_mmap
#define munmap sas_munmap
#endif
