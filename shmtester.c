#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

#define SHM_NAME    "/shmtester"
#define SHM_MAGIC   0xDEADBEEF
#define SHM_SIZE    (1024UL * 1024 * 1024)   /* 1 GiB */
#define HDR_SIZE    64
#define ENTRY_SIZE  64
#define NUM_ENTRIES ((SHM_SIZE - HDR_SIZE) / ENTRY_SIZE)  /* 16,777,215 */

typedef struct {
    uint64_t index;     /* 8 bytes */
    uint64_t value;     /* 8 bytes — deterministic function of index */
    uint8_t  fill[48];  /* 48 bytes — per-index fill pattern */
} obj_entry_t;          /* 64 bytes total */

_Static_assert(sizeof(obj_entry_t) == ENTRY_SIZE, "obj_entry_t must be 64 bytes");

typedef struct {
    uint32_t    magic;        /* offset  0 */
    uint32_t    version;      /* offset  4 */
    uint64_t    num_entries;  /* offset  8 */
    uint8_t     _pad[48];     /* offset 16, pad to 64 */
    obj_entry_t entries[];    /* offset 64 — flexible array */
} shm_layout_t;

_Static_assert(offsetof(shm_layout_t, entries) == HDR_SIZE, "header must be 64 bytes");

/* Deterministic value for entry i */
static inline uint64_t entry_value(uint64_t i)
{
    return i * 6364136223846793005ULL + 1442695040888963407ULL;
}

/* Deterministic fill byte for entry i, position j */
static inline uint8_t entry_fill(uint64_t i, int j)
{
    return (uint8_t)((i ^ (uint64_t)j) & 0xFF);
}

static void fill_entry(obj_entry_t *e, uint64_t i)
{
    e->index = i;
    e->value = entry_value(i);
    for (int j = 0; j < 48; j++)
        e->fill[j] = entry_fill(i, j);
}

static int verify_entry(const obj_entry_t *e, uint64_t i)
{
    if (e->index != i)               return 0;
    if (e->value != entry_value(i))  return 0;
    for (int j = 0; j < 48; j++)
        if (e->fill[j] != entry_fill(i, j)) return 0;
    return 1;
}

static void print_entry(const obj_entry_t *e, size_t i)
{
    printf("  [%8zu] @ %p  index=%zu  value=0x%016lx"
           "  fill[0..3]=%02x %02x %02x %02x\n",
           i, (void *)e,
           (size_t)e->index, (unsigned long)e->value,
           e->fill[0], e->fill[1], e->fill[2], e->fill[3]);
}

static void print_sample(const shm_layout_t *shm)
{
    printf("First 4 entries:\n");
    for (size_t i = 0; i < 4; i++)
        print_entry(&shm->entries[i], i);
    printf("Last 4 entries:\n");
    for (size_t i = NUM_ENTRIES - 4; i < NUM_ENTRIES; i++)
        print_entry(&shm->entries[i], i);
    printf("\n");
}

static shm_layout_t *open_shm(int writable)
{
    int flags = writable ? (O_CREAT | O_RDWR | O_TRUNC) : O_RDONLY;
    int fd = shm_open(SHM_NAME, flags, 0600);
    if (fd < 0) { perror("shm_open"); return NULL; }

    if (writable && ftruncate(fd, (off_t)SHM_SIZE) < 0) {
        perror("ftruncate");
        close(fd);
        shm_unlink(SHM_NAME);
        return NULL;
    }

    int prot = writable ? (PROT_READ | PROT_WRITE) : PROT_READ;
    void *p = mmap(NULL, SHM_SIZE, prot, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) { perror("mmap"); return NULL; }
    return (shm_layout_t *)p;
}

static int do_write(void)
{
    printf("=== WRITER ===\n");
    printf("SHM:         %s\n", SHM_NAME);
    printf("Total size:  %zu bytes (%.2f GiB)\n",
           SHM_SIZE, SHM_SIZE / (1024.0 * 1024.0 * 1024.0));
    printf("Header:      %d bytes @ offset 0\n", HDR_SIZE);
    printf("Entry size:  %d bytes\n", ENTRY_SIZE);
    printf("Entries:     %zu × %d = %zu bytes @ offset %zu\n\n",
           NUM_ENTRIES, ENTRY_SIZE, NUM_ENTRIES * ENTRY_SIZE,
           offsetof(shm_layout_t, entries));

    shm_layout_t *shm = open_shm(1);
    if (!shm) return 1;

    shm->magic       = SHM_MAGIC;
    shm->version     = 1;
    shm->num_entries = NUM_ENTRIES;
    memset(shm->_pad, 0, sizeof(shm->_pad));

    printf("Writing %zu entries...\n", NUM_ENTRIES);
    for (size_t i = 0; i < NUM_ENTRIES; i++) {
        fill_entry(&shm->entries[i], (uint64_t)i);
        if (i % 1000000 == 0) {
            printf("  %zu / %zu (%.1f%%)\r", i, NUM_ENTRIES, 100.0 * i / NUM_ENTRIES);
            fflush(stdout);
        }
    }
    printf("  %zu / %zu (100.0%%)\n\n", NUM_ENTRIES, NUM_ENTRIES);

    printf("Mapped @ %p:\n", (void *)shm);
    print_sample(shm);

    munmap(shm, SHM_SIZE);
    printf("Segment left open in /dev/shm. Run reader now.\n");
    return 0;
}

static int do_read_verify(int cleanup)
{
    printf("=== %s ===\n", cleanup ? "CLEANUP" : "READER");

    shm_layout_t *shm = open_shm(0);
    if (!shm) return 1;

    if (shm->magic != SHM_MAGIC) {
        fprintf(stderr, "Bad magic: 0x%08X (expected 0x%08X)\n",
                shm->magic, SHM_MAGIC);
        munmap(shm, SHM_SIZE);
        return 1;
    }

    printf("Segment:     %s (mapped @ %p)\n", SHM_NAME, (void *)shm);
    printf("Version:     %u\n", shm->version);
    printf("Entries:     %zu\n\n", (size_t)shm->num_entries);

    print_sample(shm);

    printf("Verifying all %zu entries...\n", NUM_ENTRIES);
    size_t errors = 0;
    for (size_t i = 0; i < NUM_ENTRIES; i++) {
        if (!verify_entry(&shm->entries[i], (uint64_t)i))
            errors++;
        if (i % 1000000 == 0) {
            printf("  %zu / %zu (%.1f%%)\r", i, NUM_ENTRIES, 100.0 * i / NUM_ENTRIES);
            fflush(stdout);
        }
    }
    printf("  %zu / %zu (100.0%%)\n", NUM_ENTRIES, NUM_ENTRIES);
    printf("Verification: %s", errors == 0 ? "PASS" : "FAIL");
    if (errors) printf(" (%zu mismatches)", errors);
    printf("\n");

    munmap(shm, SHM_SIZE);

    if (cleanup) {
        if (shm_unlink(SHM_NAME) < 0) { perror("shm_unlink"); return 1; }
        printf("\nRemoved %s\n", SHM_NAME);
    }

    return errors > 0 ? 1 : 0;
}

int main(int argc, char *argv[])
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s write | read | cleanup\n", argv[0]);
        return 1;
    }
    if (strcmp(argv[1], "write")   == 0) return do_write();
    if (strcmp(argv[1], "read")    == 0) return do_read_verify(0);
    if (strcmp(argv[1], "cleanup") == 0) return do_read_verify(1);
    fprintf(stderr, "Unknown command: %s\n", argv[1]);
    return 1;
}
