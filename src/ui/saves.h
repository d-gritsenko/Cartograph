#ifndef HOI_SAVES_H
#define HOI_SAVES_H

#include "db/db.h"
#include <stddef.h>
#include <time.h>

#define SAVES_DIR        "saves"
#define SAVES_MAX_COUNT  64

typedef struct {
    char filename[128];
    char path[256];
    time_t mtime;
    DbSaveInfo info;
} SaveEntry;

int saves_ensure_dir(void);
int saves_list(SaveEntry *out_arr, int max_count, int *out_count);
int saves_make_new_path(const char *nation_tag, char *out_path, size_t path_sz);
int saves_delete(const char *db_path);

#endif
