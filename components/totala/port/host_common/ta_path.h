/* SPDX-License-Identifier: MIT */
/*
 * Game paths to host paths. Owner of the implementation: port/host_common.
 * Callers: the host file and folder functions (port/host_common) and the C
 * runtime's file functions (components/totala/crt/src).
 *
 * A game path is what the game passes to a file function: backslashes or
 * slashes, letters in any case, an optional drive letter, absolute or
 * relative to the game's current folder. The game's own folder is C:\TA
 * and is also the current folder at start. Drive C: is the only drive.
 *
 * C:\TA is two host folders laid over each other: the home root
 * (ta_home_dir(), writable) over the data root (ta_data_dir(), possibly
 * read-only). A file is read from the home root when it exists there, else
 * from the data root. A file is always written in the home root. A game
 * path outside C:\TA names nothing.
 *
 * Names are matched without regard to letter case, as Windows does. On a
 * case-sensitive host file system the implementation finds the real name
 * by reading the folder.
 *
 * Every function is safe to call from several threads at once.
 */
#ifndef TA_PATH_H
#define TA_PATH_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TA_PATH_MAX 512

/*
 * Host path of an existing file or folder. Returns 0, or -1 when the path
 * names nothing in either root or does not fit in out.
 */
int ta_path_read(const char *game_path, char *out, size_t out_size);

/*
 * Host path, in the home root, for a file or folder that the caller will
 * create or change. Missing parent folders are created. A parent or a file
 * that exists in the home root under other letter case is reused. With
 * copy_up set, a file that exists only in the data root is copied to the
 * home root first (for append and for read-and-write opens). Returns 0, or
 * -1 for a path outside C:\TA, a failed copy or a path that does not fit.
 */
int ta_path_write(const char *game_path, char *out, size_t out_size, int copy_up);

/*
 * The game's current folder. ta_path_chdir() returns 0, or -1 when the
 * folder exists in neither root. ta_path_getcwd() writes it as a game path
 * with a drive letter and backslashes: "C:\TA" or "C:\TA\SAVEGAME", and
 * "C:\" for the root.
 */
int ta_path_chdir(const char *game_path);
void ta_path_getcwd(char *out, size_t out_size);

/*
 * The absolute game path of a game path: drive letter, backslashes, "."
 * and ".." resolved, letter case as given.
 */
void ta_path_full(const char *game_path, char *out, size_t out_size);

/*
 * Folder listing. The last part of pattern may hold * and ?, matched as
 * Windows matches a find pattern, without regard to letter case; "*.*"
 * matches every name. The entries of both roots are merged: of two equal
 * names the home root's is kept. They are returned sorted by name without
 * regard to letter case (the game depends on this order for its archive
 * files). Names keep the letter case they have on disk.
 */
typedef struct ta_dir ta_dir;

struct ta_dir_entry {
    char name[260];
    unsigned size;      /* bytes; 0 for a folder */
    unsigned mtime;     /* seconds since 1970-01-01 UTC */
    int is_dir;
    int read_only;      /* 1 when the entry exists only in a read-only data root */
};

/* Returns NULL when the folder of the pattern does not exist. */
ta_dir *ta_dir_open(const char *pattern);
/* Returns 1 and fills entry, or 0 at the end. */
int ta_dir_next(ta_dir *dir, struct ta_dir_entry *entry);
void ta_dir_close(ta_dir *dir);

/*
 * Added by port/host_common.
 *
 * ta_dir_open_dots() is ta_dir_open() plus the "." and ".." entries that a
 * Windows listing of a folder below the drive's root has, when the pattern
 * matches them. host_dir_first() uses it.
 *
 * ta_path_match() returns 1 when a name matches the last part of a find
 * pattern as ta_dir_open() matches it.
 *
 * Unless TA_MOVIES=1 is in the environment, ta_path_read() and the listings
 * hide every name that ends in ".zrb" (the port has no movie decoder yet).
 */
ta_dir *ta_dir_open_dots(const char *pattern);
int ta_path_match(const char *pattern, const char *name);

/*
 * Gives a file of the home root another name, in the place of a file that has
 * that name now. Both are game paths. Returns 1, or 0 when it failed.
 */
int ta_file_replace(const char *from, const char *to);

#ifdef __cplusplus
}
#endif

#endif
