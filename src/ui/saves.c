#define _POSIX_C_SOURCE 200809L

#include "ui/saves.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static bool ends_with_db(const char *name) {
    size_t len = strlen(name);
    return len > 3 && strcmp(name + len - 3, ".db") == 0;
}

static int cmp_save_mtime_desc(const void *a, const void *b) {
    const SaveEntry *sa = (const SaveEntry *)a;
    const SaveEntry *sb = (const SaveEntry *)b;
    if (sb->mtime > sa->mtime) return 1;
    if (sb->mtime < sa->mtime) return -1;
    return strcmp(sa->filename, sb->filename);
}

int saves_ensure_dir(void) {
    struct stat st;
    if (stat(SAVES_DIR, &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    if (mkdir(SAVES_DIR, 0755) == 0 || errno == EEXIST) {
        return 0;
    }
    return -1;
}

int saves_list(SaveEntry *out_arr, int max_count, int *out_count) {
    if (!out_arr || !out_count || max_count <= 0) {
        return -1;
    }
    *out_count = 0;
    if (saves_ensure_dir() != 0) {
        return -1;
    }

    DIR *dir = opendir(SAVES_DIR);
    if (!dir) {
        return -1;
    }

    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && count < max_count) {
        if (!ends_with_db(ent->d_name)) {
            continue;
        }
        SaveEntry *s = &out_arr[count];
        memset(s, 0, sizeof(*s));
        snprintf(s->filename, sizeof(s->filename), "%s", ent->d_name);
        snprintf(s->path, sizeof(s->path), "%s/%s", SAVES_DIR, ent->d_name);

        struct stat st;
        if (stat(s->path, &st) == 0) {
            s->mtime = st.st_mtime;
        }
        if (db_peek_save_info(s->path, &s->info) == 0) {
            count++;
        }
    }
    closedir(dir);

    if (count > 1) {
        qsort(out_arr, (size_t)count, sizeof(SaveEntry), cmp_save_mtime_desc);
    }
    *out_count = count;
    return 0;
}

int saves_make_new_path(const char *nation_tag, char *out_path, size_t path_sz) {
    if (!nation_tag || !out_path || path_sz == 0) {
        return -1;
    }
    if (saves_ensure_dir() != 0) {
        return -1;
    }
    for (int idx = 1; idx < 1000; idx++) {
        snprintf(out_path, path_sz, "%s/%s_%02d.db", SAVES_DIR, nation_tag, idx);
        struct stat st;
        if (stat(out_path, &st) != 0) {
            return 0;
        }
    }
    return -1;
}

int saves_delete(const char *db_path) {
    if (!db_path) {
        return -1;
    }
    char wal[300];
    char shm[300];
    snprintf(wal, sizeof(wal), "%s-wal", db_path);
    snprintf(shm, sizeof(shm), "%s-shm", db_path);
    int rc = remove(db_path);
    remove(wal);
    remove(shm);
    return rc;
}
