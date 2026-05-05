/*
 * filesystem.c
 *
 * Simplified Command-Line File System Simulation
 *
 * Disk Layout:
 *   - 100 blocks total, each 512 bytes
 *   - Blocks  0–9  : Free Map  (10 blocks reserved)
 *   - Blocks 10–99 : File data (90 usable blocks)
 *
 * Each file block (512 bytes) layout:
 *   - Bytes  0–31  : File name (32 bytes, null-terminated)
 *   - Bytes 32–511 : File data (480 bytes)
 *
 * Free Map:
 *   - In-memory array: freeMap[100]
 *   - 0 = free, 1 = allocated
 *   - Blocks 0–9 are always marked allocated (reserved for map storage)
 *
 * File Table:
 *   - In-memory array: fileTable[100]
 *   - fileTable[i] holds the filename stored at block i
 *   - NULL means block i holds no file
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* ─── Constants ──────────────────────────────────────────────────────────── */

#define TOTAL_BLOCKS    100
#define BLOCK_SIZE      512
#define RESERVED_BLOCKS 10          /* blocks 0-9: Free Map region  */
#define NAME_SIZE       32          /* bytes 0-31 in each block     */
#define DATA_SIZE       (BLOCK_SIZE - NAME_SIZE)   /* 480 bytes     */
#define MAX_FILENAME    (NAME_SIZE - 1)             /* 31 chars + \0 */
#define DISK_FILE       "disk.img"

/* ─── Data Structures ────────────────────────────────────────────────────── */

/*
 * freeMap[i] == 0  →  block i is free
 * freeMap[i] == 1  →  block i is allocated
 */
static int   freeMap[TOTAL_BLOCKS];

/*
 * fileTable[i] holds a dynamically-allocated copy of the filename stored
 * at block i, or NULL if block i carries no file.
 */
static char *fileTable[TOTAL_BLOCKS];

/* ─── Low-level Disk I/O ─────────────────────────────────────────────────── */

/*
 * write_block – write exactly BLOCK_SIZE bytes to block `block_num`
 * in the disk image file.
 */
static int write_block(int block_num, const unsigned char *buf) {
    FILE *fp = fopen(DISK_FILE, "r+b");
    if (!fp) {
        /* If the file doesn't exist yet, create it */
        fp = fopen(DISK_FILE, "w+b");
        if (!fp) {
            perror("Error opening disk image");
            return -1;
        }
    }
    long offset = (long)block_num * BLOCK_SIZE;
    if (fseek(fp, offset, SEEK_SET) != 0) {
        perror("fseek failed");
        fclose(fp);
        return -1;
    }
    if (fwrite(buf, 1, BLOCK_SIZE, fp) != BLOCK_SIZE) {
        perror("fwrite failed");
        fclose(fp);
        return -1;
    }
    fclose(fp);
    return 0;
}

/*
 * read_block – read exactly BLOCK_SIZE bytes from block `block_num`.
 * Returns 0 on success, -1 on error.
 */
static int read_block(int block_num, unsigned char *buf) {
    FILE *fp = fopen(DISK_FILE, "rb");
    if (!fp) {
        /* Disk not yet created – return a zeroed buffer */
        memset(buf, 0, BLOCK_SIZE);
        return 0;
    }
    long offset = (long)block_num * BLOCK_SIZE;
    if (fseek(fp, offset, SEEK_SET) != 0) {
        perror("fseek failed");
        fclose(fp);
        return -1;
    }
    size_t n = fread(buf, 1, BLOCK_SIZE, fp);
    if (n < BLOCK_SIZE) {
        /* Pad unwritten area with zeros */
        memset(buf + n, 0, BLOCK_SIZE - n);
    }
    fclose(fp);
    return 0;
}

/* ─── Free Map Persistence ───────────────────────────────────────────────── */

/*
 * save_freemap – serialise the freeMap into the first RESERVED_BLOCKS blocks
 * of the disk.  We pack one entry per byte for simplicity (max 10*512 = 5120
 * entries, well above our 100-block disk).
 */
static void save_freemap(void) {
    unsigned char buf[BLOCK_SIZE];
    memset(buf, 0, BLOCK_SIZE);
    /* Store all 100 entries in block 0; the other 9 reserved blocks are spare */
    for (int i = 0; i < TOTAL_BLOCKS; i++) {
        buf[i] = (unsigned char)freeMap[i];
    }
    write_block(0, buf);
}

/*
 * load_freemap – deserialise the freeMap from block 0 of the disk image.
 */
static void load_freemap(void) {
    unsigned char buf[BLOCK_SIZE];
    if (read_block(0, buf) == 0) {
        for (int i = 0; i < TOTAL_BLOCKS; i++) {
            freeMap[i] = buf[i];
        }
    }
    /* Always keep reserved blocks marked allocated */
    for (int i = 0; i < RESERVED_BLOCKS; i++) {
        freeMap[i] = 1;
    }
}

/* ─── File Table (in-memory only) ────────────────────────────────────────── */

/*
 * fileTable is populated at startup by scanning every file-capable block
 * (10–99) on disk and reading the filename stored in bytes 0–31.
 */
static void load_filetable(void) {
    unsigned char buf[BLOCK_SIZE];
    for (int i = 0; i < TOTAL_BLOCKS; i++) {
        /* Free any previous allocation */
        if (fileTable[i]) {
            free(fileTable[i]);
            fileTable[i] = NULL;
        }
    }
    for (int i = RESERVED_BLOCKS; i < TOTAL_BLOCKS; i++) {
        if (freeMap[i] == 1) {
            if (read_block(i, buf) == 0) {
                /* Ensure null-termination */
                buf[NAME_SIZE - 1] = '\0';
                if (buf[0] != '\0') {
                    fileTable[i] = strdup((char *)buf);
                }
            }
        }
    }
}

/* ─── Helper: find block by filename ────────────────────────────────────── */

/*
 * find_file – return the block number of the file with the given name,
 * or -1 if no such file exists.
 */
static int find_file(const char *name) {
    for (int i = RESERVED_BLOCKS; i < TOTAL_BLOCKS; i++) {
        if (fileTable[i] && strcmp(fileTable[i], name) == 0) {
            return i;
        }
    }
    return -1;
}

/* ─── Helper: find first free block ─────────────────────────────────────── */

static int first_free_block(void) {
    for (int i = RESERVED_BLOCKS; i < TOTAL_BLOCKS; i++) {
        if (freeMap[i] == 0) {
            return i;
        }
    }
    return -1;   /* disk full */
}

/* ─── System Calls ───────────────────────────────────────────────────────── */

/*
 * fs_format – wipe the entire disk, reset the free map, and clear the file
 * table.  All 90 file blocks are zeroed; blocks 0–9 remain reserved.
 */
static void fs_format(void) {
    printf("Formatting disk...\n");

    unsigned char zeroes[BLOCK_SIZE];
    memset(zeroes, 0, BLOCK_SIZE);

    /* Zero every block on the physical disk */
    for (int i = 0; i < TOTAL_BLOCKS; i++) {
        write_block(i, zeroes);
    }

    /* Reset in-memory structures */
    for (int i = 0; i < TOTAL_BLOCKS; i++) {
        freeMap[i] = (i < RESERVED_BLOCKS) ? 1 : 0;
        if (fileTable[i]) {
            free(fileTable[i]);
            fileTable[i] = NULL;
        }
    }

    save_freemap();
    printf("Disk formatted successfully. %d blocks available.\n",
           TOTAL_BLOCKS - RESERVED_BLOCKS);
}

/*
 * fs_create – allocate the first free block and write `filename` into its
 * name field.  The data area is zeroed.
 */
static void fs_create(const char *filename) {
    if (strlen(filename) == 0) {
        printf("Error: filename cannot be empty.\n");
        return;
    }
    if (strlen(filename) > MAX_FILENAME) {
        printf("Error: filename too long (max %d characters).\n", MAX_FILENAME);
        return;
    }

    /* Duplicate filenames not allowed */
    if (find_file(filename) != -1) {
        printf("Error: file '%s' already exists.\n", filename);
        return;
    }

    int block = first_free_block();
    if (block == -1) {
        printf("Error: disk is full. No free blocks available.\n");
        return;
    }

    /* Build the block: name (32 bytes) + zeroed data (480 bytes) */
    unsigned char buf[BLOCK_SIZE];
    memset(buf, 0, BLOCK_SIZE);
    strncpy((char *)buf, filename, NAME_SIZE - 1);

    /* Write to disk */
    if (write_block(block, buf) != 0) {
        printf("Error: failed to write to disk.\n");
        return;
    }

    /* Update in-memory structures */
    freeMap[block] = 1;
    fileTable[block] = strdup(filename);
    save_freemap();

    printf("File '%s' created at block %d.\n", filename, block);
}

/*
 * fs_read – print the data contents of the named file to stdout.
 */
static void fs_read(const char *filename) {
    int block = find_file(filename);
    if (block == -1) {
        printf("Error: file '%s' not found.\n", filename);
        return;
    }

    unsigned char buf[BLOCK_SIZE];
    if (read_block(block, buf) != 0) {
        printf("Error: failed to read from disk.\n");
        return;
    }

    /* Data starts at byte NAME_SIZE; ensure null-termination */
    buf[BLOCK_SIZE - 1] = '\0';
    char *data = (char *)(buf + NAME_SIZE);

    printf("--- Contents of '%s' (block %d) ---\n", filename, block);
    if (data[0] == '\0') {
        printf("(empty)\n");
    } else {
        printf("%s\n", data);
    }
    printf("--- End of '%s' ---\n", filename);
}

/*
 * fs_write – overwrite the data area of the named file with `data`.
 * Truncates silently if data exceeds DATA_SIZE – 1 characters.
 */
static void fs_write(const char *filename, const char *data) {
    int block = find_file(filename);
    if (block == -1) {
        printf("Error: file '%s' not found.\n", filename);
        return;
    }

    /* Read existing block so we preserve the name field */
    unsigned char buf[BLOCK_SIZE];
    if (read_block(block, buf) != 0) {
        printf("Error: failed to read from disk.\n");
        return;
    }

    /* Zero out the data region then copy new data */
    memset(buf + NAME_SIZE, 0, DATA_SIZE);
    strncpy((char *)(buf + NAME_SIZE), data, DATA_SIZE - 1);

    if (write_block(block, buf) != 0) {
        printf("Error: failed to write to disk.\n");
        return;
    }

    if (strlen(data) >= DATA_SIZE) {
        printf("Warning: data truncated to %d bytes.\n", DATA_SIZE - 1);
    }
    printf("Data written to '%s' (block %d).\n", filename, block);
}

/*
 * fs_delete – free the block occupied by the named file and clear it from
 * the file table.
 */
static void fs_delete(const char *filename) {
    int block = find_file(filename);
    if (block == -1) {
        printf("Error: file '%s' not found.\n", filename);
        return;
    }

    /* Zero the block on disk */
    unsigned char zeroes[BLOCK_SIZE];
    memset(zeroes, 0, BLOCK_SIZE);
    if (write_block(block, zeroes) != 0) {
        printf("Error: failed to write to disk.\n");
        return;
    }

    /* Update in-memory structures */
    freeMap[block] = 0;
    free(fileTable[block]);
    fileTable[block] = NULL;
    save_freemap();

    printf("File '%s' deleted (block %d is now free).\n", filename, block);
}

/*
 * fs_ls – list all files currently on the filesystem.
 */
static void fs_ls(void) {
    int count = 0;
    printf("%-5s  %-*s\n", "Block", MAX_FILENAME, "Filename");
    printf("-----  ");
    for (int j = 0; j < MAX_FILENAME; j++) putchar('-');
    putchar('\n');

    for (int i = RESERVED_BLOCKS; i < TOTAL_BLOCKS; i++) {
        if (fileTable[i]) {
            printf("%-5d  %s\n", i, fileTable[i]);
            count++;
        }
    }

    if (count == 0) {
        printf("(no files)\n");
    } else {
        printf("\n%d file(s), %d block(s) free.\n",
               count, TOTAL_BLOCKS - RESERVED_BLOCKS - count);
    }
}

/* ─── Input helpers ──────────────────────────────────────────────────────── */

/* Read a trimmed line from stdin into buf of size n. Returns 0 on EOF. */
static int read_line(const char *prompt, char *buf, int n) {
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(buf, n, stdin)) return 0;
    /* Strip trailing newline / carriage-return */
    int len = (int)strlen(buf);
    while (len > 0 && (buf[len-1] == '\n' || buf[len-1] == '\r'))
        buf[--len] = '\0';
    return 1;
}

/* Trim leading whitespace in-place and return pointer to first non-space. */
static char *ltrim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    return s;
}

/* ─── Startup: initialise or load existing disk ──────────────────────────── */

static void startup(void) {
    /* Initialise file table pointers */
    memset(fileTable, 0, sizeof(fileTable));

    FILE *fp = fopen(DISK_FILE, "rb");
    if (!fp) {
        /* No disk image found – create a fresh, formatted disk */
        printf("No disk image found. Creating and formatting '%s'...\n\n",
               DISK_FILE);
        fs_format();
    } else {
        fclose(fp);
        /* Load persisted state */
        load_freemap();
        load_filetable();
        printf("Disk image '%s' loaded.\n\n", DISK_FILE);
    }
}

/* ─── Main / REPL ────────────────────────────────────────────────────────── */

int main(void) {
    printf("============================================\n");
    printf("   Simplified File System Simulator (C)    \n");
    printf("============================================\n\n");

    startup();

    char input[1024];
    char name[NAME_SIZE + 16];   /* a little extra to detect overflows */
    char data[DATA_SIZE + 16];

    for (;;) {
        printf("\nCommands: format | create | read | write | delete | ls | exit\n");
        if (!read_line("fs> ", input, sizeof(input))) break;

        char *cmd = ltrim(input);
        if (*cmd == '\0') continue;   /* blank line */

        /* ── format ── */
        if (strcmp(cmd, "format") == 0) {
            char confirm[8];
            read_line("This will erase ALL data. Confirm (yes/no): ",
                      confirm, sizeof(confirm));
            if (strcmp(ltrim(confirm), "yes") == 0) {
                fs_format();
            } else {
                printf("Format cancelled.\n");
            }

        /* ── create ── */
        } else if (strcmp(cmd, "create") == 0) {
            if (!read_line("  Filename: ", name, sizeof(name))) break;
            fs_create(ltrim(name));

        /* ── read ── */
        } else if (strcmp(cmd, "read") == 0) {
            if (!read_line("  Filename: ", name, sizeof(name))) break;
            fs_read(ltrim(name));

        /* ── write ── */
        } else if (strcmp(cmd, "write") == 0) {
            if (!read_line("  Filename: ", name, sizeof(name))) break;
            if (!read_line("  Data    : ", data, sizeof(data))) break;
            fs_write(ltrim(name), data);

        /* ── delete ── */
        } else if (strcmp(cmd, "delete") == 0) {
            if (!read_line("  Filename: ", name, sizeof(name))) break;
            fs_delete(ltrim(name));

        /* ── ls ── */
        } else if (strcmp(cmd, "ls") == 0) {
            fs_ls();

        /* ── exit ── */
        } else if (strcmp(cmd, "exit") == 0 ||
                   strcmp(cmd, "quit") == 0) {
            printf("Goodbye.\n");
            break;

        } else {
            printf("Unknown command: '%s'\n", cmd);
        }
    }

    /* Free file table memory */
    for (int i = 0; i < TOTAL_BLOCKS; i++) {
        if (fileTable[i]) free(fileTable[i]);
    }
    return 0;
}
