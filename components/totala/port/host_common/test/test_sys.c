/* SPDX-License-Identifier: MIT */
/*
 * Tests of port/host_common, run by run.sh against temporary folders.
 *
 *   test_sys setup       fills the data root and the home root
 *   test_sys main        the tests
 *   test_sys settings2   a second process reads what "main" stored
 *   test_sys movies      with TA_MOVIES=1: the movie files are visible
 *   test_sys readonly    with a data root that cannot be written
 *   test_sys roots D H   the roots are D and H
 *   test_sys list        lists the archives of the real data root
 *
 * The roots come from TA_DATA_DIR and TA_HOME, as in the game.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "host.h"
#include "ta_port.h"
#include "ta_path.h"
#include "ta_sys.h"
#include "stubs.h"

static int g_pass, g_fail;
static char g_data[TA_PATH_MAX], g_home[TA_PATH_MAX];

/* ---- helpers ---- */

static void check_at(int ok, const char *what, int line)
{
    if (ok) {
        g_pass++;
    } else {
        g_fail++;
        printf("FAIL line %d: %s\n", line, what);
    }
}

static void check_str_at(const char *got, const char *want, const char *what, int line)
{
    if (got != NULL && strcmp(got, want) == 0) {
        g_pass++;
    } else {
        g_fail++;
        printf("FAIL line %d: %s\n   got  \"%s\"\n   want \"%s\"\n", line, what, got != NULL ? got : "(null)", want);
    }
}

#define CHECK(c) check_at((c) != 0, #c, __LINE__)
#define CHECK_STR(got, want) check_str_at((got), (want), #got, __LINE__)

static void mkdirs_for(const char *path)
{
    char part[TA_PATH_MAX * 2];

    snprintf(part, sizeof part, "%s", path);
    for (char *p = part + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(part, 0777);
            *p = '/';
        }
    }
}

static void write_file(const char *root, const char *rel, const char *text)
{
    char path[TA_PATH_MAX * 2];
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", root, rel);
    mkdirs_for(path);
    f = fopen(path, "wb");
    if (f == NULL) {
        printf("cannot write %s\n", path);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
}

/* Reads a host file as text. Returns its length, or -1. */
static int read_host(const char *path, char *buf, size_t size)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    buf[0] = '\0';
    if (f == NULL)
        return -1;
    n = fread(buf, 1, size - 1, f);
    buf[n] = '\0';
    fclose(f);
    return (int)n;
}

static int read_root(const char *root, const char *rel, char *buf, size_t size)
{
    char path[TA_PATH_MAX * 2];

    snprintf(path, sizeof path, "%s/%s", root, rel);
    return read_host(path, buf, size);
}

static int is_dir(const char *root, const char *rel)
{
    char path[TA_PATH_MAX * 2];
    struct stat st;

    snprintf(path, sizeof path, "%s/%s", root, rel);
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_file(const char *root, const char *rel)
{
    char path[TA_PATH_MAX * 2];
    struct stat st;

    snprintf(path, sizeof path, "%s/%s", root, rel);
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

/* The host path that ta_path_read gives, or "(none)". */
static const char *rd(const char *game_path)
{
    static char out[TA_PATH_MAX];

    if (ta_path_read(game_path, out, sizeof out) != 0)
        return "(none)";
    return out;
}

static const char *wr(const char *game_path, int copy_up)
{
    static char out[TA_PATH_MAX];

    if (ta_path_write(game_path, out, sizeof out, copy_up) != 0)
        return "(none)";
    return out;
}

static const char *in_root(const char *root, const char *rel)
{
    static char out[4][TA_PATH_MAX * 2];
    static int turn;
    char *p = out[turn++ & 3];

    snprintf(p, sizeof out[0], "%s/%s", root, rel);
    return p;
}

#define IN_DATA(rel) in_root(g_data, rel)
#define IN_HOME(rel) in_root(g_home, rel)

/* The names of a listing joined with '|'. Returns their count, or -1 for no listing. */
static int list_ta(const char *pattern, char *out, size_t size)
{
    ta_dir *d = ta_dir_open(pattern);
    struct ta_dir_entry e;
    int n = 0;

    out[0] = '\0';
    if (d == NULL)
        return -1;
    while (ta_dir_next(d, &e)) {
        snprintf(out + strlen(out), size - strlen(out), "%s%s", n != 0 ? "|" : "", e.name);
        n++;
    }
    ta_dir_close(d);
    return n;
}

/* The same through the host functions; a folder (attrib exactly 0x10) gets a '/'. */
static int list_host(const char *pattern, char *out, size_t size)
{
    struct host_dir_entry e;
    void *d = host_dir_first(pattern, &e);
    int n = 0;

    out[0] = '\0';
    if (d == NULL)
        return -1;
    do {
        snprintf(out + strlen(out), size - strlen(out), "%s%s%s", n != 0 ? "|" : "", e.name,
                 e.attrib == 0x10 ? "/" : "");
        n++;
    } while (host_dir_next(d, &e));
    host_dir_close(d);
    return n;
}

static char g_logtext[1 << 20];

static const char *log_text(void)
{
    read_root(g_home, "ta.log", g_logtext, sizeof g_logtext);
    return g_logtext;
}

static double now_ms(void)
{
    return (double)host_time_counter() / 1e6;
}

static void roots_from_env(void)
{
    const char *d = getenv("TA_DATA_DIR"), *h = getenv("TA_HOME");

    if (d == NULL || h == NULL || d[0] != '/' || h[0] != '/') {
        printf("TA_DATA_DIR and TA_HOME must be absolute paths\n");
        exit(2);
    }
    snprintf(g_data, sizeof g_data, "%s", d);
    snprintf(g_home, sizeof g_home, "%s", h);
}

/* ---- setup ---- */

static const char g_ini[] =
    "; the game's preferences\r\n"
    "[Other]\r\n"
    "Sound=3\r\n"
    "\r\n"
    "[Preferences]\r\n"
    "Sound = 7\r\n"
    "DisplayWidth=640 wide\r\n"
    "Name = \"Hello World\"\r\n"
    "Hex=0x10\r\n"
    "Neg=-12\r\n"
    "Empty=\r\n"
    "Word=abc\r\n"
    "Long=abcdefghijklmnopqrstuvwxyz\r\n"
    "  Indented = 5\r\n"
    "\r\n"
    "[WARPLEVELS]\r\n"
    "warp1campaign=Arm Campaign\r\n"
    "warp1mission=3\r\n";

static int do_setup(void)
{
    roots_from_env();
    write_file(g_data, "totala1.hpi", "HPI-ONE");
    write_file(g_data, "TOTALA2.HPI", "HPI-TWO-22");
    write_file(g_data, "Rev31.GP3", "gp3");
    write_file(g_data, "btdata.ccx", "ccx");
    write_file(g_data, "AFark.ufo", "ufo");
    write_file(g_data, "Example.tdf", "tdf");
    write_file(g_data, "readme", "r");
    write_file(g_data, "only_data.txt", "only in data\n");
    write_file(g_data, "Both.txt", "data");
    write_file(g_data, "totala.ini", g_ini);
    write_file(g_data, "Data/intro.zrb", "movie");
    write_file(g_data, "Data/Other.txt", "o");
    write_file(g_data, "camps/Arm/c1.TXT", "camp");
    write_file(g_data, "MAPS/Big Map.tnt", "bigmap");
    write_file(g_home, "both.TXT", "home");
    write_file(g_home, "savegame/Slot1.sav", "save");
    write_file(g_home, "Maps/extra.tnt", "extra");
    return 0;
}

/* ---- paths ---- */

static void test_lookup(void)
{
    char small[8];

    /* Letter case, both roots, both kinds of separator. */
    CHECK_STR(rd("C:\\TA\\TOTALA1.HPI"), IN_DATA("totala1.hpi"));
    CHECK_STR(rd("totala2.hpi"), IN_DATA("TOTALA2.HPI"));
    CHECK_STR(rd("c:/ta/CAMPS/arm/C1.txt"), IN_DATA("camps/Arm/c1.TXT"));
    CHECK_STR(rd("C:\\TA\\maps\\big map.TNT"), IN_DATA("MAPS/Big Map.tnt"));
    CHECK_STR(rd("C:\\TA\\MAPS\\EXTRA.TNT"), IN_HOME("Maps/extra.tnt"));
    CHECK_STR(rd("SaveGame\\slot1.SAV"), IN_HOME("savegame/Slot1.sav"));
    CHECK_STR(rd("\\TA\\readme"), IN_DATA("readme"));
    CHECK_STR(rd("C:\\TA"), g_home);
    CHECK_STR(rd("C:\\TA\\camps"), IN_DATA("camps"));
    /* The overlay: the home root wins. */
    CHECK_STR(rd("C:\\TA\\BOTH.txt"), IN_HOME("both.TXT"));
    /* Dots. */
    CHECK_STR(rd("C:\\TA\\camps\\..\\.\\totala1.hpi"), IN_DATA("totala1.hpi"));
    CHECK_STR(rd("..\\TA\\totala1.hpi"), IN_DATA("totala1.hpi"));
    CHECK_STR(rd("totala1.hpi."), IN_DATA("totala1.hpi"));
    CHECK_STR(rd("C:\\TA\\\\totala1.hpi"), IN_DATA("totala1.hpi"));
    /* What is not there. */
    CHECK_STR(rd("C:\\TA\\nothere.txt"), "(none)");
    CHECK_STR(rd("C:\\TA\\totala1.hpi\\x"), "(none)");
    CHECK_STR(rd("C:\\WINDOWS\\win.ini"), "(none)");
    CHECK_STR(rd("D:\\TA\\totala1.hpi"), "(none)");
    CHECK_STR(rd("C:\\TA\\*.hpi"), "(none)");
    CHECK_STR(rd("C:\\"), "(none)");
    CHECK_STR(rd(""), "(none)");
    CHECK(ta_path_read(NULL, small, sizeof small) == -1);
    CHECK(ta_path_read("C:\\TA\\totala1.hpi", small, sizeof small) == -1);
}

static void test_listing(void)
{
    char names[4096];
    struct ta_dir_entry e;
    struct host_dir_entry he;
    ta_dir *d;
    void *hd;

    /* The whole folder: both roots merged, the home root's spelling, sorted. */
    CHECK(list_ta("C:\\TA\\*.*", names, sizeof names) == 15);
    CHECK_STR(names, "AFark.ufo|both.TXT|btdata.ccx|camps|Data|Example.tdf|Maps|only_data.txt|readme|Rev31.GP3|"
                     "savegame|ta.log|totala.ini|totala1.hpi|TOTALA2.HPI");
    CHECK(list_ta("*", names, sizeof names) == 15);
    /* Patterns against names in the other letter case. */
    CHECK(list_ta("C:\\TA\\*.hpi", names, sizeof names) == 2);
    CHECK_STR(names, "totala1.hpi|TOTALA2.HPI");
    CHECK(list_ta("c:/ta/*.HPI", names, sizeof names) == 2);
    CHECK(list_ta("*.gp3", names, sizeof names) == 1);
    CHECK_STR(names, "Rev31.GP3");
    CHECK(list_ta("*.CCX", names, sizeof names) == 1);
    CHECK_STR(names, "btdata.ccx");
    CHECK(list_ta("*.ufo", names, sizeof names) == 1);
    CHECK_STR(names, "AFark.ufo");
    CHECK(list_ta("totala?.hpi", names, sizeof names) == 2);
    CHECK(list_ta("totala??.hpi", names, sizeof names) == 2);
    CHECK(list_ta("?otala1.hpi", names, sizeof names) == 1);
    CHECK(list_ta("????", names, sizeof names) == 2);
    CHECK_STR(names, "Data|Maps");
    CHECK(list_ta("t*a?.HPI", names, sizeof names) == 2);
    CHECK(list_ta("read*.*", names, sizeof names) == 1);
    CHECK_STR(names, "readme");
    CHECK(list_ta("*.", names, sizeof names) == 5);
    CHECK_STR(names, "camps|Data|Maps|readme|savegame");
    CHECK(list_ta("*.t?t", names, sizeof names) == 2);
    CHECK_STR(names, "both.TXT|only_data.txt");
    /* No match in a folder that exists; a folder that does not exist. */
    CHECK(list_ta("*.h", names, sizeof names) == 0);
    CHECK(list_ta("C:\\TA\\nodir\\*.*", names, sizeof names) == -1);
    CHECK(list_ta("D:\\TA\\*.*", names, sizeof names) == -1);
    CHECK(list_ta("C:\\WINDOWS\\*.*", names, sizeof names) == -1);
    CHECK(list_ta("C:\\TA\\totala1.hpi\\*.*", names, sizeof names) == -1);
    /* A folder below, in both roots under two spellings. */
    CHECK(list_ta("C:\\TA\\maps\\*.tnt", names, sizeof names) == 2);
    CHECK_STR(names, "Big Map.tnt|extra.tnt");
    CHECK(list_ta("camps\\arm\\*.*", names, sizeof names) == 1);
    CHECK_STR(names, "c1.TXT");
    /* One name without a pattern: the entry under its real name. */
    CHECK(list_ta("C:\\TA\\TOTALA1.hpi", names, sizeof names) == 1);
    CHECK_STR(names, "totala1.hpi");
    CHECK(list_ta("C:\\TA\\nothere.hpi", names, sizeof names) == 0);
    /* The drive's root holds the game folder only. */
    CHECK(list_ta("C:\\*.*", names, sizeof names) == 1);
    CHECK_STR(names, "TA");

    /* The fields of an entry. */
    d = ta_dir_open("C:\\TA\\totala2.hpi");
    CHECK(d != NULL && ta_dir_next(d, &e) == 1);
    CHECK(e.size == 10 && e.is_dir == 0 && e.read_only == 0 && e.mtime != 0);
    CHECK(ta_dir_next(d, &e) == 0);
    ta_dir_close(d);
    d = ta_dir_open("C:\\TA\\camps");
    CHECK(d != NULL && ta_dir_next(d, &e) == 1 && e.is_dir == 1 && e.size == 0);
    ta_dir_close(d);
    ta_dir_close(NULL);

    /* The host functions: as above, with "." and ".." as Windows lists them. */
    CHECK(list_host("C:\\TA\\*.*", names, sizeof names) == 17);
    CHECK_STR(names, "./|../|AFark.ufo|both.TXT|btdata.ccx|camps/|Data/|Example.tdf|Maps/|only_data.txt|readme|"
                     "Rev31.GP3|savegame/|ta.log|totala.ini|totala1.hpi|TOTALA2.HPI");
    CHECK(list_host("C:\\TA\\*.hpi", names, sizeof names) == 2);
    CHECK_STR(names, "totala1.hpi|TOTALA2.HPI");
    CHECK(list_host("C:\\TA\\maps\\*", names, sizeof names) == 4);
    CHECK_STR(names, "./|../|Big Map.tnt|extra.tnt");
    CHECK(list_host("C:\\TA\\*.h", names, sizeof names) == -1);
    CHECK(list_host("C:\\TA\\nodir\\*.*", names, sizeof names) == -1);
    CHECK(list_host("C:\\*.*", names, sizeof names) == 1);
    CHECK_STR(names, "TA/");
    hd = host_dir_first("C:\\TA\\TOTALA2.hpi", &he);
    CHECK(hd != NULL);
    CHECK_STR(he.name, "TOTALA2.HPI");
    CHECK(he.attrib == HOST_ATTR_ARCHIVE && he.size == 10 && he.time_write != 0);
    CHECK(host_dir_next(hd, &he) == 0);
    host_dir_close(hd);
    host_dir_close(NULL);
    CHECK(sizeof(struct host_dir_entry) == 272);

    /* The pattern matcher on its own. */
    CHECK(ta_path_match("*.*", "noext") == 1);
    CHECK(ta_path_match("*.hpi", "A.HPI") == 1);
    CHECK(ta_path_match("*.hpi", "a.hpi.bak") == 0);
    CHECK(ta_path_match("a?c", "abc") == 1 && ta_path_match("a?c", "ac") == 0);
    CHECK(ta_path_match("ab?", "ab") == 1 && ta_path_match("ab??.x", "ab.x") == 1);
    CHECK(ta_path_match("name", "NAME") == 1 && ta_path_match("name", "names") == 0);
    CHECK(ta_path_match("*.", "noext") == 1 && ta_path_match("*.", "has.ext") == 0);
    CHECK(ta_path_match("*a*b*", "xxaxxbxx") == 1 && ta_path_match("*a*b*", "xxbxxaxx") == 0);
    CHECK(ta_path_match("", "x") == 0);
}

static void test_movies_hidden(void)
{
    char names[512];

    /* No movie decoder yet: the game must not see the movie files. */
    CHECK_STR(rd("C:\\TA\\data\\intro.zrb"), "(none)");
    CHECK_STR(rd("C:\\TA\\DATA\\INTRO.ZRB"), "(none)");
    CHECK_STR(rd("C:\\TA\\data\\other.txt"), IN_DATA("Data/Other.txt"));
    CHECK(host_file_open_read("C:\\TA\\data\\intro.zrb") == NULL);
    CHECK(list_ta("C:\\TA\\data\\*.*", names, sizeof names) == 1);
    CHECK_STR(names, "Other.txt");
    CHECK(list_ta("C:\\TA\\data\\*.zrb", names, sizeof names) == 0);
    CHECK(list_ta("C:\\TA\\data\\intro.zrb", names, sizeof names) == 0);
    CHECK(list_host("C:\\TA\\data\\*.ZRB", names, sizeof names) == -1);
}

static void test_write_paths(void)
{
    char buf[256], small[8];

    /* A new file below new folders: the folders are made, the file is not. */
    CHECK_STR(wr("C:\\TA\\NewDir\\Sub\\file.dat", 0), IN_HOME("NewDir/Sub/file.dat"));
    CHECK(is_dir(g_home, "NewDir/Sub") && !is_file(g_home, "NewDir/Sub/file.dat"));
    /* What the home root has under another spelling is used again. */
    CHECK_STR(wr("SAVEGAME\\slot1.SAV", 0), IN_HOME("savegame/Slot1.sav"));
    CHECK_STR(wr("C:\\TA\\maps\\new.tnt", 0), IN_HOME("Maps/new.tnt"));
    CHECK_STR(wr("C:\\TA\\BOTH.TXT", 1), IN_HOME("both.TXT"));
    CHECK(read_root(g_home, "both.TXT", buf, sizeof buf) == 4 && strcmp(buf, "home") == 0);
    /* A file of the data root: a new home path without copy_up, a copy with it. */
    CHECK_STR(wr("C:\\TA\\example.tdf", 0), IN_HOME("example.tdf"));
    CHECK(!is_file(g_home, "example.tdf") && !is_file(g_home, "Example.tdf"));
    CHECK_STR(wr("C:\\TA\\ONLY_DATA.TXT", 1), IN_HOME("only_data.txt"));
    CHECK(read_root(g_home, "only_data.txt", buf, sizeof buf) == 13 && strcmp(buf, "only in data\n") == 0);
    CHECK(read_root(g_data, "only_data.txt", buf, sizeof buf) == 13);
    CHECK_STR(rd("C:\\TA\\only_data.txt"), IN_HOME("only_data.txt"));
    /* The same below a folder that only the data root has. */
    CHECK_STR(wr("camps\\arm\\C1.txt", 1), IN_HOME("camps/arm/c1.TXT"));
    CHECK(read_root(g_home, "camps/arm/c1.TXT", buf, sizeof buf) == 4 && strcmp(buf, "camp") == 0);
    CHECK(!is_file(g_home, "camps/arm/c1.TXT.tmp"));
    /* copy_up with nothing to copy is a new path. */
    CHECK_STR(wr("C:\\TA\\fresh.txt", 1), IN_HOME("fresh.txt"));
    CHECK(!is_file(g_home, "fresh.txt"));
    /* The game folder itself. */
    CHECK_STR(wr("C:\\TA", 0), g_home);
    /* Refused. */
    CHECK_STR(wr("C:\\WINDOWS\\x.ini", 0), "(none)");
    CHECK_STR(wr("D:\\TA\\x.ini", 0), "(none)");
    CHECK_STR(wr("C:\\TA\\*.x", 0), "(none)");
    CHECK_STR(wr("C:\\TA\\totala1.hpi\\below.txt", 0), "(none)");
    CHECK_STR(wr("C:\\TA\\totala1.hpi\\deeper\\below.txt", 0), "(none)");
    CHECK(!is_dir(g_home, "totala1.hpi"));
    CHECK_STR(wr("C:\\TA\\both.txt\\below.txt", 0), "(none)");
    CHECK_STR(wr("", 0), "(none)");
    CHECK(ta_path_write("C:\\TA\\x.txt", small, sizeof small, 0) == -1);
}

static void test_cwd(void)
{
    char buf[TA_PATH_MAX], tiny[4];

    ta_path_getcwd(buf, sizeof buf);
    CHECK_STR(buf, "C:\\TA");
    CHECK(ta_path_chdir("C:\\TA\\SaveGame") == 0);
    ta_path_getcwd(buf, sizeof buf);
    CHECK_STR(buf, "C:\\TA\\SaveGame");
    CHECK_STR(rd("slot1.sav"), IN_HOME("savegame/Slot1.sav"));
    CHECK_STR(rd("..\\totala1.hpi"), IN_DATA("totala1.hpi"));
    ta_path_full("x\\y.txt", buf, sizeof buf);
    CHECK_STR(buf, "C:\\TA\\SaveGame\\x\\y.txt");
    CHECK(ta_path_chdir("..") == 0);
    ta_path_getcwd(buf, sizeof buf);
    CHECK_STR(buf, "C:\\TA");
    /* A folder that only the data root has. */
    CHECK(ta_path_chdir("camps\\ARM") == 0);
    ta_path_getcwd(buf, sizeof buf);
    CHECK_STR(buf, "C:\\TA\\camps\\ARM");
    CHECK_STR(rd("c1.txt"), IN_HOME("camps/arm/c1.TXT"));
    /* The drive's root. */
    CHECK(ta_path_chdir("C:\\") == 0);
    ta_path_getcwd(buf, sizeof buf);
    CHECK_STR(buf, "C:\\");
    CHECK_STR(rd("TA\\totala1.hpi"), IN_DATA("totala1.hpi"));
    CHECK(ta_path_chdir("ta") == 0);
    ta_path_getcwd(buf, sizeof buf);
    CHECK_STR(buf, "C:\\ta");
    CHECK_STR(rd("totala1.hpi"), IN_DATA("totala1.hpi"));
    /* Refused: the cwd stays. */
    CHECK(ta_path_chdir("C:\\TA\\nope") == -1);
    CHECK(ta_path_chdir("C:\\TA\\totala1.hpi") == -1);
    CHECK(ta_path_chdir("C:\\WINDOWS") == -1);
    CHECK(ta_path_chdir("D:\\") == -1);
    CHECK(ta_path_chdir("") == -1);
    ta_path_getcwd(buf, sizeof buf);
    CHECK_STR(buf, "C:\\ta");
    CHECK(ta_path_chdir("C:\\TA") == 0);
    ta_path_getcwd(tiny, sizeof tiny);
    CHECK_STR(tiny, "C:\\");

    ta_path_full("camps\\..\\x.y", buf, sizeof buf);
    CHECK_STR(buf, "C:\\TA\\x.y");
    ta_path_full("D:\\foo\\bar\\", buf, sizeof buf);
    CHECK_STR(buf, "D:\\foo\\bar");
    ta_path_full("\\", buf, sizeof buf);
    CHECK_STR(buf, "C:\\");
    ta_path_full("/TA/a/b", buf, sizeof buf);
    CHECK_STR(buf, "C:\\TA\\a\\b");
    ta_path_full("..\\..\\..\\x", buf, sizeof buf);
    CHECK_STR(buf, "C:\\x");
    ta_path_full("", buf, sizeof buf);
    CHECK_STR(buf, "C:\\TA");
}

/* ---- the host's files ---- */

static void test_files(void)
{
    char buf[256];
    void *f, *many[40];
    int opened = 0;

    /* Reading. */
    f = host_file_open_read("C:\\TA\\TOTALA2.hpi");
    CHECK(f != NULL);
    CHECK(host_file_size(f) == 10);
    CHECK(host_file_read(f, buf, 4) == 4 && memcmp(buf, "HPI-", 4) == 0);
    CHECK(host_file_size(f) == 10);
    CHECK(host_file_seek(f, 0, HOST_SEEK_CUR) == 4);
    CHECK(host_file_seek(f, -2, HOST_SEEK_END) == 8);
    CHECK(host_file_read(f, buf, 100) == 2 && memcmp(buf, "22", 2) == 0);
    CHECK(host_file_read(f, buf, 100) == 0);
    CHECK(host_file_seek(f, 1, HOST_SEEK_SET) == 1);
    CHECK(host_file_seek(f, 2, HOST_SEEK_CUR) == 3);
    CHECK(host_file_seek(f, -50, HOST_SEEK_SET) == -1);
    CHECK(host_file_seek(f, 0, 7) == -1);
    CHECK(host_file_write(f, "x", 1) == 0);
    host_file_close(f);
    CHECK(host_file_open_read("C:\\TA\\nothere.bin") == NULL);
    CHECK(host_file_open_read("C:\\TA\\camps") == NULL);
    CHECK(host_file_open_read("C:\\TA") == NULL);
    CHECK(host_file_open_read("") == NULL);
    CHECK(host_file_read(NULL, buf, 4) == 0 && host_file_size(NULL) == -1);
    host_file_close(NULL);

    /* Many files open at one time. */
    for (int i = 0; i < 40; i++) {
        many[i] = host_file_open_read(i & 1 ? "totala1.hpi" : "C:\\TA\\BTDATA.CCX");
        opened += many[i] != NULL;
    }
    CHECK(opened == 40);
    for (int i = 0; i < 40; i++)
        host_file_close(many[i]);

    /* A new file: write, read back, cut. */
    f = host_file_create("C:\\TA\\out\\New.bin", 0);
    CHECK(f != NULL && is_file(g_home, "out/New.bin"));
    CHECK(host_file_write(f, "0123456789", 10) == 10);
    CHECK(host_file_size(f) == 10);
    CHECK(host_file_seek(f, 2, HOST_SEEK_SET) == 2);
    CHECK(host_file_read(f, buf, 3) == 3 && memcmp(buf, "234", 3) == 0);
    CHECK(host_file_truncate(f, 4) == 1);
    CHECK(host_file_size(f) == 4);
    host_file_close(f);
    CHECK(read_root(g_home, "out/New.bin", buf, sizeof buf) == 4 && strcmp(buf, "0123") == 0);
    /* It is found at once, under any letter case, and in a listing. */
    CHECK_STR(rd("C:\\TA\\OUT\\NEW.BIN"), IN_HOME("out/New.bin"));
    CHECK(list_ta("out\\*.bin", buf, sizeof buf) == 1);
    /* Creating it again empties it. */
    f = host_file_create("C:\\TA\\OUT\\new.BIN", 0);
    CHECK(f != NULL && host_file_size(f) == 0);
    host_file_close(f);
    CHECK(!is_file(g_home, "OUT/new.BIN") && is_file(g_home, "out/New.bin"));
    /* A text file. */
    f = host_file_create("C:\\TA\\out\\text.txt", HOST_FILE_TEXT);
    CHECK(f != NULL && host_file_write(f, "line\n", 5) == 5);
    host_file_close(f);
    CHECK(read_root(g_home, "out/text.txt", buf, sizeof buf) == 5);
    /* A file over a file of the data root: the data root keeps its own. */
    f = host_file_create("C:\\TA\\README", 0);
    CHECK(f != NULL && host_file_write(f, "mine", 4) == 4);
    host_file_close(f);
    CHECK(read_root(g_home, "README", buf, sizeof buf) == 4);
    CHECK(read_root(g_data, "readme", buf, sizeof buf) == 1 && strcmp(buf, "r") == 0);
    CHECK_STR(rd("C:\\TA\\readme"), IN_HOME("README"));
    CHECK(host_file_create("C:\\WINDOWS\\x.txt", 0) == NULL);
    CHECK(host_file_create("C:\\TA\\camps", 0) == NULL);
    CHECK(host_file_create("C:\\TA\\DATA", 0) == NULL && !is_file(g_home, "DATA"));
    CHECK(host_file_open_append("C:\\TA\\Data") == NULL && !is_file(g_home, "Data"));

    /* Appending to a file of the data root copies it up first. */
    f = host_file_open_append("C:\\TA\\EXAMPLE.TDF");
    CHECK(f != NULL && host_file_write(f, "+more", 5) == 5);
    host_file_close(f);
    CHECK(read_root(g_home, "Example.tdf", buf, sizeof buf) == 8 && strcmp(buf, "tdf+more") == 0);
    CHECK(read_root(g_data, "Example.tdf", buf, sizeof buf) == 3);
    f = host_file_open_append("C:\\TA\\example.tdf");
    CHECK(f != NULL && host_file_write(f, "!", 1) == 1);
    CHECK(host_file_size(f) == 9);
    CHECK(host_file_seek(f, 0, HOST_SEEK_SET) == 0 && host_file_read(f, buf, 3) == 3 && memcmp(buf, "tdf", 3) == 0);
    host_file_close(f);
    f = host_file_open_append("C:\\TA\\out\\ErrorLog.txt");
    CHECK(f != NULL && host_file_write(f, "a", 1) == 1);
    host_file_close(f);
    CHECK(read_root(g_home, "out/ErrorLog.txt", buf, sizeof buf) == 1);

    /* Folders. */
    CHECK(host_dir_create("C:\\TA\\NewFolder") == 0 && is_dir(g_home, "NewFolder"));
    CHECK(host_dir_create("C:\\TA\\NEWFOLDER") == 0 && !is_dir(g_home, "NEWFOLDER"));
    CHECK(host_dir_create("C:\\TA\\camps") == 0 && !is_dir(g_home, "camps/Arm"));
    CHECK(host_dir_create("C:\\TA\\a1\\b2\\c3") == 0 && is_dir(g_home, "a1/b2/c3"));
    CHECK(host_dir_create("C:\\TA\\totala1.hpi") == -1);
    CHECK(host_dir_create("C:\\WINDOWS\\Temp") == -1);
    CHECK(host_dir_set_current("C:\\TA\\newfolder") == 1);
    ta_path_getcwd(buf, sizeof buf);
    CHECK_STR(buf, "C:\\TA\\newfolder");
    CHECK(host_dir_set_current("C:\\TA\\nope") == 0);
    CHECK(host_dir_set_current("C:\\TA") == 1);

    /* Names. */
    memset(buf, '#', sizeof buf);
    CHECK(host_file_exe_path(buf, 64) == 16);
    CHECK_STR(buf, "C:\\TA\\TotalA.exe");
    CHECK(host_file_exe_path(buf, 8) == 8);
    CHECK_STR(buf, "C:\\TA\\T");
    CHECK(host_file_full_path("totala1.hpi", buf, sizeof buf) == 17);
    CHECK_STR(buf, "C:\\TA\\totala1.hpi");
    CHECK(host_file_full_path("totala1.hpi", buf, 17) == 18);
    CHECK(host_file_full_path("savegame\\", buf, sizeof buf) == 15);
    CHECK_STR(buf, "C:\\TA\\savegame\\");
    CHECK(host_file_full_path("C:\\", buf, sizeof buf) == 3);
    CHECK_STR(buf, "C:\\");
    CHECK(host_file_full_path("", buf, sizeof buf) == 0);
}

static void test_ini(void)
{
    static const char ini[] = "C:\\TA\\totala.ini";
    char buf[256];

    CHECK(host_file_config_int(ini, "Preferences", "Sound", 99) == 7);
    CHECK(host_file_config_int("C:\\TA\\\\TOTALA.INI", "preferences", "SOUND", 99) == 7);
    CHECK(host_file_config_int(ini, "Other", "Sound", 99) == 3);
    CHECK(host_file_config_int(ini, "Preferences", "DisplayWidth", 99) == 640);
    CHECK(host_file_config_int(ini, "Preferences", "Hex", 99) == 16);
    CHECK(host_file_config_int(ini, "Preferences", "Neg", 99) == -12);
    CHECK(host_file_config_int(ini, "Preferences", "Empty", 99) == 0);
    CHECK(host_file_config_int(ini, "Preferences", "Word", 99) == 0);
    CHECK(host_file_config_int(ini, "Preferences", "Indented", 99) == 5);
    CHECK(host_file_config_int(ini, "Preferences", "Missing", 99) == 99);
    CHECK(host_file_config_int(ini, "NoSection", "Sound", 99) == 99);
    CHECK(host_file_config_int(ini, "Preferences", "warp1mission", 99) == 99);
    CHECK(host_file_config_int("C:\\TA\\nothere.ini", "Preferences", "Sound", 99) == 99);
    CHECK(host_file_config_int("totala.ini", "Preferences", "Sound", 99) == 99);
    CHECK(host_file_config_int(ini, "WARPLEVELS", "warp1mission", 0) == 3);

    CHECK(host_file_config_string(ini, "Preferences", "Name", "default", buf, sizeof buf) == 11);
    CHECK_STR(buf, "Hello World");
    CHECK(host_file_config_string(ini, "WARPLEVELS", "warp1campaign", "default", buf, 0x100) == 12);
    CHECK_STR(buf, "Arm Campaign");
    CHECK(host_file_config_string(ini, "WARPLEVELS", "warp9campaign", "default", buf, 0x100) == 7);
    CHECK_STR(buf, "default");
    CHECK(host_file_config_string(ini, "Preferences", "Missing", "dflt  ", buf, sizeof buf) == 4);
    CHECK_STR(buf, "dflt");
    CHECK(host_file_config_string(ini, "Preferences", "Missing", NULL, buf, sizeof buf) == 0);
    CHECK_STR(buf, "");
    CHECK(host_file_config_string(ini, "Preferences", "Long", "", buf, 8) == 7);
    CHECK_STR(buf, "abcdefg");
    CHECK(host_file_config_string(ini, "Preferences", "Empty", "x", buf, sizeof buf) == 0);
    /* Lists of names: each ends in a zero, the list in one more. */
    memset(buf, '#', sizeof buf);
    CHECK(host_file_config_string(ini, NULL, NULL, "", buf, sizeof buf) == 29);
    CHECK(memcmp(buf, "Other\0Preferences\0WARPLEVELS\0\0", 30) == 0);
    memset(buf, '#', sizeof buf);
    CHECK(host_file_config_string(ini, "Preferences", NULL, "", buf, sizeof buf) == 57);
    CHECK(memcmp(buf, "Sound\0DisplayWidth\0Name\0", 24) == 0 && buf[56] == '\0' && buf[57] == '\0');
}

/* ---- settings ---- */

static void test_settings(void)
{
    static const unsigned char blob[6] = {1, 0, 0xff, 0, 0x7f, 9};
    static const char app[] = "Total Annihilation";
    unsigned char out[64];
    char text[4096];
    unsigned int size;
    int value;

    /* Nothing stored yet. */
    value = 1234;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Width", HOST_SETTING_INT, &value, NULL) == 0 && value == 1234);
    /* An int. */
    value = 640;
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, "Width", HOST_SETTING_INT, &value, 4) == 1);
    value = 0;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Width", HOST_SETTING_INT, &value, NULL) == 1 && value == 640);
    value = -5;
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, "Negative", HOST_SETTING_INT, &value, 4) == 1);
    value = 0;
    CHECK(host_setting_get(HOST_SCOPE_GAME, "total annihilation", "NEGATIVE", HOST_SETTING_INT, &value, NULL) == 1);
    CHECK(value == -5);
    /* A string: the size is its capacity, then its length with the zero. */
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, "Name", HOST_SETTING_STRING, "Commander", 0) == 1);
    memset(out, '#', sizeof out);
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Name", HOST_SETTING_STRING, out, &size) == 1);
    CHECK(size == 10 && strcmp((char *)out, "Commander") == 0);
    /* Too small a buffer: read, but not copied, and the size says what it needs. */
    memset(out, '#', sizeof out);
    size = 4;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Name", HOST_SETTING_STRING, out, &size) == 1);
    CHECK(size == 10 && out[0] == '#');
    /* A blob with zero bytes in it. */
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, "Blob", HOST_SETTING_BLOB, blob, sizeof blob) == 1);
    memset(out, '#', sizeof out);
    size = 0x40;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Blob", HOST_SETTING_BLOB, out, &size) == 1);
    CHECK(size == 6 && memcmp(out, blob, 6) == 0 && out[6] == '#');
    /* A value is bytes: a read under another type gives the same bytes. */
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Width", HOST_SETTING_BLOB, out, &size) == 1 && size == 4);
    CHECK(out[0] == 0x80 && out[1] == 0x02 && out[2] == 0 && out[3] == 0);
    /* Missing values and sections. */
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Nope", HOST_SETTING_STRING, out, &size) == 0);
    CHECK(host_setting_get(HOST_SCOPE_GAME, "Other App", "Width", HOST_SETTING_INT, &value, NULL) == 0);
    /* Another section, awkward names, awkward text; the default value (no name). */
    value = 7;
    CHECK(host_setting_set(HOST_SCOPE_GAME, "Total Annihilation\\Sub [x]", "a=b;c", HOST_SETTING_INT, &value, 4) == 1);
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, "Text", HOST_SETTING_STRING, " two\nlines\\ and\ttab ", 0) == 1);
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, NULL, HOST_SETTING_STRING, "default value", 0) == 1);
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, "Empty", HOST_SETTING_STRING, "", 0) == 1);
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, "Digits", HOST_SETTING_STRING, "12345", 0) == 1);
    /* Overwriting with another type and size. */
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, "Changes", HOST_SETTING_BLOB, blob, 3) == 1);
    CHECK(host_setting_set(HOST_SCOPE_GAME, app, "Changes", HOST_SETTING_STRING, "now text", 0) == 1);
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Changes", HOST_SETTING_STRING, out, &size) == 1 && size == 9);

    /* The machine's settings: no access, and the buffer is left alone. */
    memset(out, '#', sizeof out);
    size = 0x20;
    CHECK(host_setting_get(HOST_SCOPE_SYSTEM, "AudioCD\\shell", NULL, HOST_SETTING_STRING, out, &size) ==
          HOST_SETTING_NO_ACCESS);
    CHECK(out[0] == '#' && size == 0x20);
    CHECK(host_setting_get(HOST_SCOPE_SYSTEM_READ, "X", "y", HOST_SETTING_INT, &value, NULL) == HOST_SETTING_NO_ACCESS);
    CHECK(host_setting_set(HOST_SCOPE_SYSTEM, "AudioCD\\shell", NULL, HOST_SETTING_STRING, "", 1) ==
          HOST_SETTING_NO_ACCESS);

    /* The file. */
    CHECK(read_root(g_home, "settings.ini", text, sizeof text) > 0);
    CHECK(strstr(text, "[Total Annihilation]\n") != NULL);
    CHECK(strstr(text, "Width=int:640\n") != NULL);
    CHECK(strstr(text, "Name=str:Commander\n") != NULL);
    CHECK(strstr(text, "Blob=hex:0100ff007f09\n") != NULL);
    CHECK(strstr(text, "Text=str: two\\nlines\\\\ and\\ttab \n") != NULL);
    CHECK(strstr(text, "[Total Annihilation\\Sub %5Bx%5D]\n") != NULL);
    CHECK(strstr(text, "a%3Db%3Bc=int:7\n") != NULL);
    CHECK(!is_file(g_home, "settings.ini.tmp"));
}

/* A second process: the file of test_settings() read back. */
static void test_settings_again(void)
{
    static const unsigned char blob[6] = {1, 0, 0xff, 0, 0x7f, 9};
    static const char app[] = "Total Annihilation";
    unsigned char out[64];
    unsigned int size;
    int value = 0;

    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Width", HOST_SETTING_INT, &value, NULL) == 1 && value == 640);
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Negative", HOST_SETTING_INT, &value, NULL) == 1 && value == -5);
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Name", HOST_SETTING_STRING, out, &size) == 1 && size == 10);
    CHECK_STR((char *)out, "Commander");
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Blob", HOST_SETTING_BLOB, out, &size) == 1 && size == 6);
    CHECK(memcmp(out, blob, 6) == 0);
    CHECK(host_setting_get(HOST_SCOPE_GAME, "Total Annihilation\\Sub [x]", "a=b;c", HOST_SETTING_INT, &value, NULL) == 1);
    CHECK(value == 7);
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Text", HOST_SETTING_STRING, out, &size) == 1 && size == 21);
    CHECK_STR((char *)out, " two\nlines\\ and\ttab ");
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, NULL, HOST_SETTING_STRING, out, &size) == 1);
    CHECK_STR((char *)out, "default value");
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Empty", HOST_SETTING_STRING, out, &size) == 1 && size == 1);
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Digits", HOST_SETTING_STRING, out, &size) == 1 && size == 6);
    CHECK_STR((char *)out, "12345");
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, app, "Changes", HOST_SETTING_STRING, out, &size) == 1 && size == 9);
    /* Values typed by hand, with no prefix. */
    CHECK(host_setting_get(HOST_SCOPE_GAME, "By Hand", "Number", HOST_SETTING_INT, &value, NULL) == 1 && value == 42);
    size = sizeof out;
    CHECK(host_setting_get(HOST_SCOPE_GAME, "By Hand", "Word", HOST_SETTING_STRING, out, &size) == 1 && size == 6);
    CHECK_STR((char *)out, "hello");
}

/* ---- threads, mutexes, events ---- */

#if defined(__i386__) || defined(__x86_64__)
static unsigned short get_cw(void)
{
    unsigned short cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    return cw;
}

static void set_cw(unsigned short cw)
{
    __asm__ volatile("fldcw %0" : : "m"(cw));
}
#else
static unsigned short get_cw(void)
{
    return 0;
}

static void set_cw(unsigned short cw)
{
    (void)cw;
}
#endif

struct thread_info {
    void *done;             /* event */
    void *param_seen;
    unsigned int id, id_again;
    unsigned short cw;
    int big_stack_ok;
};

static void thread_report(void *param)
{
    struct thread_info *info = param;
    volatile char big[600 * 1024];

    /* More stack than the game asked for: the host gives at least 1 MiB. */
    for (size_t i = 0; i < sizeof big; i += 4096)
        big[i] = (char)i;
    info->big_stack_ok = big[8192] == 0;
    info->param_seen = param;
    info->id = host_thread_id();
    info->id_again = host_thread_id();
    info->cw = get_cw();
    host_event_set(info->done);
}

static void *raw_thread(void *arg)
{
    *(unsigned short *)arg = get_cw();
    return NULL;
}

static void *g_mutex;
static volatile int g_counter;
static int g_workers_done;

static void thread_count(void *param)
{
    for (int i = 0; i < 20000; i++) {
        host_mutex_lock(g_mutex);
        host_mutex_lock(g_mutex);
        g_counter = g_counter + 1;
        host_mutex_unlock(g_mutex);
        host_mutex_unlock(g_mutex);
    }
    __atomic_add_fetch(&g_workers_done, 1, __ATOMIC_SEQ_CST);
    host_event_set(param);
}

static volatile int g_got_lock;

static void thread_wants_lock(void *param)
{
    host_mutex_lock(g_mutex);
    g_got_lock = 1;
    host_mutex_unlock(g_mutex);
    host_event_set(param);
}

static void test_threads(void)
{
    struct thread_info a, b;
    unsigned short old_cw = get_cw(), want_cw = (unsigned short)((old_cw & ~0x0f00) | 0x0e00), raw_cw = 0;
    void *all_done;
    pthread_t raw;
    int target = 5;

    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    a.done = host_event_create(0, 0);
    b.done = host_event_create(0, 0);

    /* A new thread starts with the x87 control word of its maker. */
    set_cw(want_cw);
    CHECK(host_thread_start(thread_report, 0x8000, &a) == 1);
    CHECK(host_thread_start(thread_report, 0, &b) == 1);
    pthread_create(&raw, NULL, raw_thread, &raw_cw);
    pthread_join(raw, NULL);
    set_cw(old_cw);
    CHECK(host_event_wait(a.done, 5000) == 1 && host_event_wait(b.done, 5000) == 1);
    CHECK(a.param_seen == &a && b.param_seen == &b);
    CHECK(a.big_stack_ok && b.big_stack_ok);
    CHECK(a.cw == want_cw && b.cw == want_cw);
    printf("info: x87 control word: maker 0x%04x, host thread 0x%04x, plain pthread 0x%04x (%s)\n", want_cw, a.cw,
           raw_cw, raw_cw == want_cw ? "Linux hands it on by itself" : "Linux does NOT hand it on by itself");
    CHECK(get_cw() == old_cw);
    /* Thread ids: not 0, the same on each call, one for each thread. */
    CHECK(a.id != 0 && b.id != 0 && a.id != b.id);
    CHECK(a.id == a.id_again && host_thread_id() != 0 && host_thread_id() == host_thread_id());
    CHECK(host_thread_id() != a.id && host_thread_id() != b.id);
    CHECK(host_thread_start(NULL, 0, NULL) == 0);
    host_thread_set_priority(2);
    host_thread_set_priority(-15);
    host_event_destroy(a.done);
    host_event_destroy(b.done);

    CHECK(host_atomic_exchange(&target, 9) == 5 && target == 9);
    CHECK(host_atomic_exchange(&target, 0) == 9 && target == 0);

    /* A mutex: the same thread may lock it again; other threads wait. */
    g_mutex = host_mutex_create();
    CHECK(g_mutex != NULL);
    all_done = host_event_create(0, 0);
    host_mutex_lock(g_mutex);
    host_mutex_lock(g_mutex);
    host_mutex_lock(g_mutex);
    CHECK(host_thread_start(thread_wants_lock, 0, all_done) == 1);
    host_sleep_ms(50);
    CHECK(g_got_lock == 0);
    host_mutex_unlock(g_mutex);
    host_mutex_unlock(g_mutex);
    host_sleep_ms(20);
    CHECK(g_got_lock == 0);
    host_mutex_unlock(g_mutex);
    CHECK(host_event_wait(all_done, 5000) == 1 && g_got_lock == 1);
    for (int i = 0; i < 4; i++)
        CHECK(host_thread_start(thread_count, 0, all_done) == 1);
    for (int i = 0; i < 4; i++)
        host_event_wait(all_done, 10000);
    /* An auto-reset event may fold two sets into one: wait for the count too. */
    for (int i = 0; i < 1000 && __atomic_load_n(&g_workers_done, __ATOMIC_SEQ_CST) < 4; i++)
        host_sleep_ms(5);
    CHECK(g_workers_done == 4 && g_counter == 80000);
    host_event_destroy(all_done);
    host_mutex_destroy(g_mutex);
    host_mutex_lock(NULL);
    host_mutex_unlock(NULL);
    host_mutex_destroy(NULL);
}

struct waiter {
    void *event;
    unsigned int timeout;
    int result;
    int finished;
};

static void thread_wait(void *param)
{
    struct waiter *w = param;

    w->result = host_event_wait(w->event, w->timeout);
    __atomic_store_n(&w->finished, 1, __ATOMIC_SEQ_CST);
}

static void thread_set_later(void *param)
{
    host_sleep_ms(40);
    host_event_set(param);
}

static int finished(struct waiter *w)
{
    return __atomic_load_n(&w->finished, __ATOMIC_SEQ_CST);
}

static void test_events(void)
{
    struct waiter w1, w2;
    void *ev;
    double t0, dt;

    /* Auto-reset: one wait takes the signal. */
    ev = host_event_create(0, 0);
    CHECK(ev != NULL);
    CHECK(host_event_wait(ev, 0) == 0);
    t0 = now_ms();
    CHECK(host_event_wait(ev, 60) == 0);
    dt = now_ms() - t0;
    CHECK(dt >= 60.0 && dt < 500.0);
    host_event_set(ev);
    host_event_set(ev);
    CHECK(host_event_wait(ev, 0) == 1);
    CHECK(host_event_wait(ev, 0) == 0);
    /* Set from another thread while this one waits. */
    CHECK(host_thread_start(thread_set_later, 0, ev) == 1);
    t0 = now_ms();
    CHECK(host_event_wait(ev, 5000) == 1);
    dt = now_ms() - t0;
    CHECK(dt >= 30.0 && dt < 2000.0);
    CHECK(host_thread_start(thread_set_later, 0, ev) == 1);
    CHECK(host_event_wait(ev, HOST_WAIT_FOREVER) == 1);
    CHECK(host_event_wait(ev, 1) == 0);
    /* One set wakes one of two waiters. */
    memset(&w1, 0, sizeof w1);
    memset(&w2, 0, sizeof w2);
    w1.event = w2.event = ev;
    w1.timeout = w2.timeout = 400;
    CHECK(host_thread_start(thread_wait, 0, &w1) == 1 && host_thread_start(thread_wait, 0, &w2) == 1);
    host_sleep_ms(50);
    host_event_set(ev);
    for (int i = 0; i < 400 && !(finished(&w1) && finished(&w2)); i++)
        host_sleep_ms(5);
    CHECK(finished(&w1) && finished(&w2) && w1.result + w2.result == 1);
    host_event_destroy(ev);

    /* Manual reset: stays set for every waiter until it is reset. */
    ev = host_event_create(1, 0);
    memset(&w1, 0, sizeof w1);
    memset(&w2, 0, sizeof w2);
    w1.event = w2.event = ev;
    w1.timeout = w2.timeout = HOST_WAIT_FOREVER;
    CHECK(host_thread_start(thread_wait, 0, &w1) == 1 && host_thread_start(thread_wait, 0, &w2) == 1);
    host_sleep_ms(30);
    CHECK(!finished(&w1) && !finished(&w2));
    host_event_set(ev);
    for (int i = 0; i < 400 && !(finished(&w1) && finished(&w2)); i++)
        host_sleep_ms(5);
    CHECK(finished(&w1) && finished(&w2) && w1.result == 1 && w2.result == 1);
    CHECK(host_event_wait(ev, 0) == 1 && host_event_wait(ev, 10) == 1);
    host_event_reset(ev);
    CHECK(host_event_wait(ev, 0) == 0);
    host_event_destroy(ev);

    /* Signalled from the start. */
    ev = host_event_create(0, 1);
    CHECK(host_event_wait(ev, 0) == 1 && host_event_wait(ev, 0) == 0);
    host_event_destroy(ev);
    ev = host_event_create(1, 1);
    CHECK(host_event_wait(ev, HOST_WAIT_FOREVER) == 1 && host_event_wait(ev, 0) == 1);
    host_event_destroy(ev);

    /* No event. */
    CHECK(host_event_wait(NULL, 10) == 0);
    host_event_set(NULL);
    host_event_reset(NULL);
    host_event_destroy(NULL);
}

static void test_time(void)
{
    unsigned int t0 = host_time_ms(), t1;
    unsigned long long c0, c1, shortest = ~0ull, total = 0;
    double a;
    int forward = 1;

    /* Starts near 0 and never goes back. */
    CHECK(t0 >= 1000 && t0 < 120000);
    for (int i = 0; i < 1000; i++) {
        t1 = host_time_ms();
        forward &= t1 >= t0;
        t0 = t1;
    }
    CHECK(forward);
    /* A sleep of 1 ms is never shorter than 1 ms. */
    for (int i = 0; i < 200; i++) {
        c0 = host_time_counter();
        host_sleep_ms(1);
        c1 = host_time_counter();
        if (c1 - c0 < shortest)
            shortest = c1 - c0;
        total += c1 - c0;
    }
    CHECK(shortest >= 1000000ull);
    printf("info: host_sleep_ms(1): shortest %.3f ms, mean %.3f ms over 200 calls\n", (double)shortest / 1e6,
           (double)total / 200e6);
    a = now_ms();
    host_sleep_ms(25);
    CHECK(now_ms() - a >= 25.0 && now_ms() - a < 500.0);
    t0 = host_time_ms();
    host_sleep_ms(30);
    t1 = host_time_ms();
    CHECK(t1 - t0 >= 29 && t1 - t0 < 500);
    a = now_ms();
    for (int i = 0; i < 100; i++)
        host_sleep_ms(0);
    CHECK(now_ms() - a < 200.0);
    CHECK(host_time_counter() > c0);
    CHECK((long long)host_wall_seconds() - (long long)time(NULL) <= 1 &&
          (long long)time(NULL) - (long long)host_wall_seconds() <= 1);
}

/* ---- memory ---- */

/* Runs fn(arg) in a child. Returns its exit code, or 1000 + the signal that ended it. */
static int in_child(void (*fn)(void *), void *arg)
{
    pid_t pid;
    int status = 0;

    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        /* Keep the children's own output out of the test's (TA_TEST_SHOW=1 shows it). */
        if (getenv("TA_TEST_SHOW") == NULL)
            dup2(open("/dev/null", O_WRONLY), 2);
        fn(arg);
        _exit(0);
    }
    waitpid(pid, &status, 0);
    if (WIFSIGNALED(status))
        return 1000 + WTERMSIG(status);
    return WEXITSTATUS(status);
}

static void child_write_byte(void *arg)
{
    *(volatile char *)arg = 1;
}

static void child_read_byte(void *arg)
{
    volatile char c = *(volatile char *)arg;
    (void)c;
}

static void test_memory(void)
{
    const unsigned int reserve = 256u << 20, commit = 32u << 20;
    struct host_memory status;
    unsigned char *base, *p, *q, *heap_page;
    unsigned int peak_committed = 0, peak_touched = 0, size = 0;
    const void *image = NULL;
    void *blocks[64];
    int zero = 1, distinct = 1;

    /* As the game does at its start: reserve 256 MiB, commit 32 MiB. */
    base = host_mem_reserve(reserve);
    CHECK(base != NULL && ((uintptr_t)base & 0xffff) == 0);
    CHECK(sizeof(void *) != 4 || (uintptr_t)base + reserve <= 0x80000000u);
    printf("info: 256 MiB reserved at %p\n", (void *)base);
    CHECK(host_mem_readable(base, 1) == 0);
    CHECK(in_child(child_read_byte, base) == 1000 + SIGSEGV);
    CHECK(host_mem_commit(base, commit) == base);
    /* (A probe reads its pages, so it counts as a touch: only a few here.) */
    CHECK(host_mem_readable(base, 1) == 1 && host_mem_readable(base, 3 * 4096) == 1);
    CHECK(host_mem_readable(base + commit - 1, 1) == 1 && host_mem_readable(base + commit, 1) == 0);
    CHECK(host_mem_readable(base + commit - 4, 8) == 0);
    for (unsigned int i = 0; i < (2u << 20); i += 4096)
        zero &= base[i] == 0;
    CHECK(zero);
    memset(base, 0xaa, 3u << 20);
    /* A commit again keeps what is there; one further on gives its page's start. */
    CHECK(host_mem_commit(base, 4096) == base && base[100] == 0xaa);
    p = base + (64u << 20);
    CHECK(host_mem_commit(p + 100, 5000) == p);
    CHECK(host_mem_readable(p, 8192) == 1 && host_mem_readable(p + 8192, 1) == 0);
    p[8191] = 7;
    /* Decommitted pages are gone, and read as zero when committed again. */
    host_mem_decommit(base + 4096, 8192);
    CHECK(host_mem_readable(base + 4096, 1) == 0 && host_mem_readable(base + 4096 + 8191, 1) == 0);
    CHECK(host_mem_readable(base, 4096) == 1 && host_mem_readable(base + 12288, 1) == 1);
    CHECK(base[0] == 0xaa && base[12288] == 0xaa);
    CHECK(host_mem_commit(base + 4096, 8192) == base + 4096);
    CHECK(base[4096] == 0 && base[12287] == 0);
    /* Outside every range. */
    CHECK(host_mem_commit(base + reserve, 4096) == NULL);
    CHECK(host_mem_commit(base + reserve - 4096, 8192) == NULL);
    CHECK(host_mem_commit(NULL, 4096) == NULL);
    CHECK(host_mem_commit((void *)&zero, 16) == NULL);

    /* Protection. */
    CHECK(host_mem_protect(base, 8192, HOST_MEM_READONLY) == 1);
    CHECK(base[0] == 0xaa);
    CHECK(in_child(child_write_byte, base) == 1000 + SIGSEGV);
    CHECK(in_child(child_write_byte, base + 8192) == 0);
    CHECK(host_mem_protect(base, 8192, HOST_MEM_READWRITE) == 1);
    base[0] = 0x55;
    CHECK(base[0] == 0x55);
    CHECK(host_mem_protect(base + commit, 4096, HOST_MEM_READONLY) == 0);
    CHECK(host_mem_protect(NULL, 4096, HOST_MEM_READONLY) == 0);
    /* The game also protects whole pages of its heap. */
    heap_page = NULL;
    CHECK(posix_memalign((void **)&heap_page, 4096, 8192) == 0);
    heap_page[0] = 1;
    CHECK(host_mem_protect(heap_page, 4096, HOST_MEM_READONLY) == 1);
    CHECK(in_child(child_write_byte, heap_page) == 1000 + SIGSEGV);
    CHECK(host_mem_protect(heap_page, 4096, HOST_MEM_READWRITE) == 1);
    heap_page[0] = 2;
    free(heap_page);

    /* The marks: all that was committed, and only what was written. */
    ta_mem_peaks(&peak_committed, &peak_touched);
    CHECK(peak_committed == commit + 8192);
    CHECK(peak_touched >= (3u << 20) && peak_touched < (5u << 20));
    printf("info: committed most %u KiB, touched most %u KiB\n", peak_committed >> 10, peak_touched >> 10);

    /* A second range; a range at a given place. */
    q = host_mem_reserve(1u << 20);
    CHECK(q != NULL && ((uintptr_t)q & 0xffff) == 0 && (q >= base + reserve || q + (1u << 20) <= base));
    CHECK(host_mem_reserve_at(q, 1u << 20) == 0);
    CHECK(host_mem_reserve_at(base + (1u << 20), 65536) == 0);
    host_mem_release(q + 4096);
    CHECK(host_mem_commit(q, 4096) == q);
    host_mem_release(q);
    CHECK(host_mem_commit(q, 4096) == NULL);
    CHECK(host_mem_reserve_at(q, 1u << 20) == 1);
    CHECK(host_mem_commit(q + 65536, 65536) == q + 65536 && q[65536] == 0);
    CHECK(host_mem_reserve_at(q + 4096, 4096) == 0);
    /* Size 0 decommits the whole range, at its start only. */
    q[65536] = 3;
    host_mem_decommit(q + 65536, 0);
    CHECK(host_mem_readable(q + 65536, 1) == 1);
    host_mem_decommit(q, 0);
    CHECK(host_mem_readable(q + 65536, 1) == 0);
    host_mem_release(q);
    CHECK(host_mem_reserve(0) == NULL);
    host_mem_release(NULL);
    host_mem_decommit(NULL, 4096);

    /* The whole range goes: its place can be reserved again. */
    host_mem_release(base);
    CHECK(host_mem_readable(base, 1) == 0);
    ta_mem_peaks(&peak_committed, NULL);
    CHECK(peak_committed == commit + 8192 + 65536);
    CHECK(host_mem_reserve_at(base, 65536) == 1);
    host_mem_release(base);

    /* Readable. */
    CHECK(host_mem_readable(&zero, sizeof zero) == 1);
    CHECK(host_mem_readable("text", 5) == 1);
    CHECK(host_mem_readable(NULL, 1) == 0 && host_mem_readable((void *)16, 4) == 0);
    CHECK(host_mem_readable(NULL, 0) == 1);
    CHECK(host_mem_readable((void *)(uintptr_t)-4096, 8192) == 0);

    /* The small heap. */
    for (int i = 0; i < 64; i++) {
        unsigned int n = i == 0 ? 0 : i < 32 ? (unsigned int)i * 37 : i <= 50 ? 1u << (i - 26) : 5000u * (unsigned int)(i - 50);
        blocks[i] = host_mem_alloc(n);
        if (blocks[i] != NULL)
            memset(blocks[i], i, n);
        for (int j = 0; j < i; j++)
            distinct &= blocks[i] != blocks[j];
    }
    CHECK(distinct && blocks[0] != NULL && blocks[63] != NULL);
    CHECK(((uintptr_t)blocks[5] & 7) == 0 && ((uintptr_t)blocks[63] & 7) == 0);
    CHECK(*(unsigned char *)blocks[31] == 31 && ((unsigned char *)blocks[31])[31 * 37 - 1] == 31);
    for (int i = 0; i < 64; i++)
        host_mem_free(blocks[i]);
    p = host_mem_alloc(100);
    q = host_mem_alloc(100);
    CHECK(p != NULL && q != NULL && p != q);
    host_mem_free(p);
    CHECK(host_mem_alloc(100) == (void *)p);
    host_mem_free(p);
    host_mem_free(q);
    host_mem_free(NULL);

    /* The program's own image. */
    CHECK(host_image_range(&image, &size) == 1 && image != NULL && size != 0);
    CHECK((uintptr_t)(void *)test_memory >= (uintptr_t)image && (uintptr_t)(void *)test_memory < (uintptr_t)image + size);
    CHECK((uintptr_t)&g_pass >= (uintptr_t)image && (uintptr_t)&g_pass < (uintptr_t)image + size);

    /* A fixed machine: 32 MiB, or what TA_MEM_MB says; three quarters free. */
    unsetenv("TA_MEM_MB");
    host_memory_status(&status);
    CHECK(status.total == 32u << 20 && status.available == 24u << 20);
    setenv("TA_MEM_MB", "28", 1);
    host_memory_status(&status);
    CHECK(status.total == 28u << 20 && status.available == 21u << 20);
    setenv("TA_MEM_MB", "99999", 1);
    host_memory_status(&status);
    CHECK((int)status.total > 0 && status.total == 2047u << 20);
    unsetenv("TA_MEM_MB");
}

/* ---- the rest of the system ---- */

static void test_system(void)
{
    char buf[64];
    const char *log;

    setenv("TA_USER", "Tester", 1);
    memset(buf, '#', sizeof buf);
    CHECK(host_user_name(buf, sizeof buf) == 7);
    CHECK_STR(buf, "Tester");
    CHECK(host_user_name(buf, 7) == 7 && host_user_name(buf, 6) == 0 && host_user_name(NULL, 0) == 0);
    unsetenv("TA_USER");
    CHECK(host_user_name(buf, sizeof buf) >= 2);

    CHECK(host_instance_running("Total Annihilation") == 0);
    CHECK(host_lib_open("DebugHelper.dll") == NULL);
    CHECK(host_lib_symbol(NULL, "DebugFunc1") == NULL);
    host_lib_close(NULL);
    CHECK(host_clipboard_text_get(NULL, buf, sizeof buf) == 0);
    stub_message_count = 0;
    CHECK(host_debug_helper(7) == 7 && stub_message_count == 1);
    CHECK_STR(stub_message_title, "Cavedog");
    host_debug_break();

    /* The log: one line for each line of text, with a stamp, in the file too. */
    host_log("first line of two\nsecond line of two\n");
    host_log("no line end");
    host_log("\n");
    host_log("");
    host_log(NULL);
    ta_log("number %d and text %s\nwith a line end inside", 5, "five");
    log = log_text();
    CHECK(strncmp(log, "[     0.0", 9) == 0 && strstr(log, "] sys: data root ") != NULL);
    CHECK(strstr(log, "] first line of two\n[") != NULL && strstr(log, "] second line of two\n[") != NULL);
    CHECK(strstr(log, "] no line end\n[") != NULL);
    CHECK(strstr(log, "] number 5 and text five with a line end inside\n") != NULL);
    CHECK(strstr(log, "\n\n") == NULL && strstr(log, "]  \n") == NULL && strstr(log, "] \n") == NULL);
    CHECK(strstr(log, "debug break") != NULL);
    CHECK(strstr(log, "a line before ta_sys_init") == NULL);
    CHECK(strstr(log, "lib: \"DebugHelper.dll\" not found") != NULL);
}

static void test_net(void)
{
    static unsigned char rec[0x4ed + 16];
    struct host_net *net = (struct host_net *)(void *)rec;
    struct host_net_pair *pair;
    struct host_guid guid = {{1, 2, 3, 4}};
    unsigned int pair_words[4] = {5, 6, 0x77777777, 0x77777777};
    unsigned char packet[32];
    unsigned int size = sizeof packet, id = 0;
    int conn = 0, value;

    pair = (struct host_net_pair *)(void *)pair_words;
    memset(rec, 0, sizeof rec);
    memset(rec + 0x4ed, 0xee, 16);
    host_net_init_defaults(net);
    memcpy(&value, rec + 0x4dd, 4);
    CHECK(value == 0x10);
    memcpy(&value, rec + 0x4e1, 4);
    CHECK(value == 0x5dc);
    /* No DirectPlay: nothing connects, nothing is listed, nothing crashes. */
    CHECK(host_net_get_connections(net, packet, packet, packet, &guid) == 0);
    CHECK(memcmp(rec + 0x43d, &guid, 16) == 0);
    CHECK(host_net_init_lobbied_connection(net) == 0);
    CHECK(host_net_init_connection(net, &conn) == 0);
    memset(rec + 0x4e9, 0x11, 4);
    CHECK(host_net_get_games(net, packet, NULL) == -1);
    memcpy(&value, rec + 0x4e9, 4);
    CHECK(value == 0);
    CHECK(host_net_enum_sessions_result() == 0);
    CHECK(host_net_create_new_game(net, "game", "", 1, 2, 3, 4) == 0);
    CHECK(host_net_create_or_join_lobby_game(net, NULL, 0, 0, 0, 0, 0) == 0);
    CHECK(host_net_join_game(net, &guid) == 0);
    CHECK(host_net_update_game_info(net, "game", "", 1, 2, 3, 4) == 0);
    CHECK(host_net_add_player(net, &id, "s", "l", "n", 3, 1) == 0 && id == 0);
    CHECK(host_net_remove_player(net, 1) == 0);
    CHECK(host_net_send_packet(net, 1, 2, packet, 4) == (int)0x887700aa);
    CHECK(host_net_receive_packet(net, packet, &size) == (int)0x887700aa && size == sizeof packet);
    CHECK(host_net_get_player_name(net, 1, packet, &size) == (int)0x88770140);
    CHECK(host_net_set_player_name(net, 1, packet, 0) == (int)0x88770140);
    CHECK(host_net_enum_players(net, NULL, NULL, NULL, 0) == (int)0x88770140);
    CHECK(host_net_create_compound_address(net, packet, 1, packet, &size) == (int)0x88770140);
    CHECK(host_net_enum_address(net, NULL, packet, 4, NULL) == (int)0x88770140);
    CHECK(host_net_password_required(net) == 0);
    rec[0x462] = 0x04;
    CHECK(host_net_password_required(net) == 0x400);
    CHECK(host_net_quit_game(net) == 1);
    memset(rec + 0x4c1, 0x22, 24);
    host_net_uninit(net);
    for (int i = 0x4c1; i < 0x4d9; i++)
        if (rec[i] != 0)
            conn = -1;
    CHECK(conn == 0 && rec[0x4ed] == 0xee);
    CHECK(host_net_create_play_interface(&guid, pair) < 0);
    CHECK(pair_words[0] == 0 && pair_words[1] == 0 && pair_words[2] == 0x77777777);
    CHECK(host_net_get_player_address(pair, 1, packet, &size) == (int)0x88770140);
    CHECK(host_net_release_play_interface(pair) == 0);
    CHECK(host_net_register_application("TA", "TotalA.exe", "", "C:\\TA") == 0);
    CHECK(host_net_online_button(1, (char *)packet, sizeof packet, NULL) == 2);
    CHECK(host_net_online_link_info(packet) == 0);
    CHECK(host_net_online_load_config("x.cfg", packet, sizeof packet) == 0);
    host_net_online_unload();
    host_net_free(NULL);
    CHECK(host_net_guarantee_packets(1) == 0 && host_net_guarantee_packets(0) == 1);
    CHECK(strstr(host_net_error_string(0), " - ") != NULL);
    CHECK(strstr(host_net_error_string((int)0x887700aa), "NOCONNECTION - ") != NULL);
    CHECK(strstr(host_net_error_string((int)0x80004005), " - ") != NULL);
    CHECK(strstr(host_net_error_string(12345), " - ") != NULL);
}

/* ---- the ways out, each in a child process ---- */

static volatile int g_never = 0;

static void cleanup_marker(void)
{
    char path[TA_PATH_MAX * 2];
    int fd;

    snprintf(path, sizeof path, "%s/cleanup-ran", g_home);
    fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) {
        if (write(fd, "x", 1) != 1)
            _exit(9);
        close(fd);
    }
}

static void cleanup_hangs(void)
{
    for (;;)
        pause();
}

static int deep(int n)
{
    volatile char pad[1024];

    pad[0] = (char)n;
    if (g_never)
        return 0;
    return deep(n + 1) + pad[0];
}

static void thread_bad_write(void *param)
{
    *(volatile int *)param = 1;
}

static void thread_deep(void *param)
{
    (void)param;
    deep(0);
}

static void child_exit(void *arg)
{
    (void)arg;
    host_exit(7);
}

static void child_fatal(void *arg)
{
    (void)arg;
    host_fatal(NULL, "Title", "Text of the error");
}

static void child_fatal_quiet(void *arg)
{
    (void)arg;
    host_fatal(NULL, "Quiet", NULL);
}

static void child_crash(void *arg)
{
    host_crash_set_cleanup(cleanup_marker);
    host_crash_install();
    host_crash_install();
    *(volatile int *)arg = 1;
}

static void child_crash_thread(void *arg)
{
    host_crash_set_cleanup(cleanup_marker);
    host_crash_install();
    host_thread_start(thread_bad_write, 0, arg);
    host_sleep_ms(5000);
}

static void child_crash_deep(void *arg)
{
    (void)arg;
    host_crash_set_cleanup(cleanup_marker);
    host_crash_install();
    host_thread_start(thread_deep, 0, NULL);
    host_sleep_ms(5000);
}

static void child_crash_divide(void *arg)
{
    volatile int zero = 0;

    host_crash_install();
    *(volatile int *)arg = 10 / zero;
}

static void child_crash_hang(void *arg)
{
    host_crash_set_cleanup(cleanup_hangs);
    host_crash_install();
    *(volatile int *)arg = 1;
}

static void child_crash_no_cleanup(void *arg)
{
    host_crash_install();
    *(volatile int *)arg = 1;
}

static int g_report_cleanups;

static void cleanup_count(void)
{
    g_report_cleanups++;
}

static void test_exits(void)
{
    char buf[512];
    const char *log;
    double t0;
    int dummy;

    CHECK(in_child(child_exit, NULL) == 7);
    log = log_text();
    CHECK(strstr(log, "stub ta_rt_exit 7") != NULL && strstr(log, "mem (exit): committed now") != NULL);

    CHECK(in_child(child_fatal, NULL) == 1);
    log = log_text();
    CHECK(strstr(log, "fatal: Title: Text of the error") != NULL);
    CHECK(strstr(log, "stub host_message: [Title] Text of the error (style 3)") != NULL);
    CHECK(strstr(log, "stub ta_rt_exit 1") != NULL);
    CHECK(in_child(child_fatal_quiet, NULL) == 1);
    log = log_text();
    CHECK(strstr(log, "fatal: Quiet: (no text)") != NULL && strstr(log, "stub host_message: [Quiet]") == NULL);

    /* Faults: a report, the game's cleanup, exit code 3. */
    CHECK(in_child(child_crash, NULL) == 3);
    log = log_text();
    CHECK(strstr(log, "crash: SIGSEGV") != NULL && strstr(log, "fault address 0x00000000") != NULL);
    CHECK(strstr(log, "crash: backtrace:") != NULL && strstr(log, "crash: exit 3") != NULL);
    CHECK(strstr(log, "mem (crash): committed now") != NULL);
    CHECK(read_root(g_home, "cleanup-ran", buf, sizeof buf) == 1);
    CHECK(in_child(child_crash_thread, (void *)0x10) == 3);
    log = log_text();
    CHECK(strstr(log, "fault address 0x00000010") != NULL);
    CHECK(read_root(g_home, "cleanup-ran", buf, sizeof buf) == 2);
    /* A stack that ran out: the handler has a stack of its own. */
    CHECK(in_child(child_crash_deep, NULL) == 3);
    CHECK(read_root(g_home, "cleanup-ran", buf, sizeof buf) == 3);
    CHECK(in_child(child_crash_divide, &dummy) == 3);
    log = log_text();
    CHECK(strstr(log, "crash: SIGFPE") != NULL);
    CHECK(in_child(child_crash_no_cleanup, NULL) == 3);
    /* A cleanup that never returns does not keep the process. */
    t0 = now_ms();
    CHECK(in_child(child_crash_hang, NULL) == 3);
    CHECK(now_ms() - t0 >= 3000.0 && now_ms() - t0 < 9000.0);

    /* The game's own report of an exception it caught. */
    host_crash_set_cleanup(cleanup_count);
    host_crash_report(NULL, "TestHandler");
    host_crash_set_cleanup(NULL);
    host_crash_report((void *)0x1234, NULL);
    CHECK(g_report_cleanups == 1);
    CHECK(read_root(g_home, "ErrorLog.txt", buf, sizeof buf) > 0 && strstr(buf, "\"TestHandler\"") != NULL);
    log = log_text();
    CHECK(strstr(log, "crash report: caught by \"TestHandler\"") != NULL);
}

/* ---- modes ---- */

static int finish(const char *mode)
{
    printf("%s: %d passed, %d failed\n", mode, g_pass, g_fail);
    return g_fail != 0;
}

static int do_main(void)
{
    char *argv[] = {"test_sys", "-testmode", "C:\\TA\\my scenario.txt", "", NULL};

    roots_from_env();
    /* Before ta_sys_init: a command line and a log already. */
    CHECK_STR(host_command_line(), "C:\\TA\\TotalA.exe -modules=native");
    ta_log("test: a line before ta_sys_init (stderr only)");
    CHECK(ta_log_fd() == -1);

    ta_sys_init(4, argv);
    CHECK_STR(host_command_line(), "C:\\TA\\TotalA.exe -testmode \"C:\\TA\\my scenario.txt\" \"\" -modules=native");
    CHECK_STR(ta_sys_cmdline_tail(), "-testmode \"C:\\TA\\my scenario.txt\" \"\" -modules=native");
    CHECK(ta_sys_cmdline_tail() == host_command_line() + 17);
    CHECK_STR(ta_data_dir(), g_data);
    CHECK_STR(ta_home_dir(), g_home);
    CHECK(ta_log_fd() >= 0 && ta_movies_enabled() == 0 && ta_roots_same() == 0);

    test_listing();
    test_lookup();
    test_movies_hidden();
    test_write_paths();
    test_cwd();
    test_files();
    test_ini();
    test_settings();
    test_threads();
    test_events();
    test_time();
    test_memory();
    test_system();
    test_net();
    test_exits();
    return finish("main");
}

static int do_settings2(void)
{
    char *argv[] = {"test_sys", NULL};
    FILE *f;
    char path[TA_PATH_MAX * 2];

    roots_from_env();
    /* A person adds a section by hand before the game starts again. */
    snprintf(path, sizeof path, "%s/settings.ini", g_home);
    f = fopen(path, "a");
    if (f != NULL) {
        fputs("\n# typed by hand\n[By Hand]\nNumber = 42\nWord=hello\n", f);
        fclose(f);
    }
    ta_sys_init(1, argv);
    test_settings_again();
    return finish("settings2");
}

static int do_movies(void)
{
    char *argv[] = {"test_sys", "/MODULES=wasm", "-x", NULL};
    char names[512], buf[16];
    void *f;

    roots_from_env();
    ta_sys_init(3, argv);
    /* A -modules option of the caller's own stays the only one. */
    CHECK_STR(host_command_line(), "C:\\TA\\TotalA.exe /MODULES=wasm -x");
    CHECK(ta_movies_enabled() == 1);
    CHECK_STR(rd("C:\\TA\\data\\INTRO.zrb"), IN_DATA("Data/intro.zrb"));
    CHECK(list_ta("C:\\TA\\data\\*.*", names, sizeof names) == 2);
    CHECK_STR(names, "intro.zrb|Other.txt");
    CHECK(list_host("C:\\TA\\data\\*.zrb", names, sizeof names) == 1);
    f = host_file_open_read("C:\\TA\\data\\intro.zrb");
    CHECK(f != NULL && host_file_read(f, buf, sizeof buf) == 5);
    host_file_close(f);
    return finish("movies");
}

static int do_readonly(void)
{
    char *argv[] = {"test_sys", NULL};
    struct host_dir_entry he;
    struct ta_dir_entry e;
    ta_dir *d;
    void *hd, *f;
    char buf[64];

    roots_from_env();
    ta_sys_init(1, argv);
    if (!ta_data_read_only()) {
        printf("readonly: skipped (this user can write a read-only folder)\n");
        return 0;
    }
    /* A file that only the read-only data root has says so; a home file does not. */
    d = ta_dir_open("C:\\TA\\totala1.hpi");
    CHECK(d != NULL && ta_dir_next(d, &e) == 1 && e.read_only == 1);
    ta_dir_close(d);
    d = ta_dir_open("C:\\TA\\both.txt");
    CHECK(d != NULL && ta_dir_next(d, &e) == 1 && e.read_only == 0);
    ta_dir_close(d);
    hd = host_dir_first("C:\\TA\\btdata.ccx", &he);
    CHECK(hd != NULL && he.attrib == (HOST_ATTR_ARCHIVE | HOST_ATTR_READONLY));
    host_dir_close(hd);
    hd = host_dir_first("C:\\TA\\Data", &he);
    CHECK(hd != NULL && he.attrib == HOST_ATTR_DIRECTORY);
    host_dir_close(hd);
    /* Writing still works: it goes to the home root. */
    f = host_file_open_append("C:\\TA\\Rev31.gp3");
    CHECK(f != NULL && host_file_write(f, "+", 1) == 1);
    host_file_close(f);
    CHECK(read_root(g_home, "Rev31.GP3", buf, sizeof buf) == 4 && read_root(g_data, "Rev31.GP3", buf, sizeof buf) == 3);
    f = host_file_create("C:\\TA\\Data\\new.txt", 0);
    CHECK(f != NULL);
    host_file_close(f);
    CHECK(is_file(g_home, "Data/new.txt") && !is_file(g_data, "Data/new.txt"));
    return finish("readonly");
}

static int do_roots(const char *want_data, const char *want_home)
{
    char *argv[] = {"test_sys", NULL};
    struct stat st;

    ta_sys_init(1, argv);
    CHECK_STR(ta_data_dir(), want_data);
    CHECK_STR(ta_home_dir(), want_home);
    CHECK(stat(want_home, &st) == 0 && S_ISDIR(st.st_mode));
    CHECK(ta_log_fd() >= 0);
    return finish("roots");
}

/* The archives of the real data root, as the game will see them. Reads only. */
static int do_list(void)
{
    static const char *const patterns[] = {"C:\\TA\\*.hpi", "C:\\TA\\*.ufo", "C:\\TA\\*.ccx", "C:\\TA\\*.gp3"};
    char *argv[] = {"test_sys", NULL};
    char out[TA_PATH_MAX], name[64];
    struct host_dir_entry e;
    struct stat st;
    double t0, miss, hit;
    void *d;

    ta_sys_init(1, argv);
    if (stat(ta_data_dir(), &st) != 0) {
        printf("list: no data root at %s\n", ta_data_dir());
        return 0;
    }
    printf("data root: %s\n", ta_data_dir());
    for (size_t i = 0; i < sizeof patterns / sizeof patterns[0]; i++) {
        int n = 0;

        printf("%s:", patterns[i] + 6);
        d = host_dir_first(patterns[i], &e);
        if (d != NULL) {
            do {
                printf(" %s", e.name);
                n++;
            } while (host_dir_next(d, &e));
            host_dir_close(d);
        }
        printf("  (%d)\n", n);
    }
    /* What a lookup costs: the game tries every name on disk before its archives. */
    t0 = now_ms();
    for (int i = 0; i < 2000; i++) {
        snprintf(name, sizeof name, "C:\\TA\\gamedata\\file%d.tdf", i);
        if (ta_path_read(name, out, sizeof out) == 0)
            printf("unexpected: %s\n", name);
    }
    miss = (now_ms() - t0) / 2000.0;
    t0 = now_ms();
    for (int i = 0; i < 2000; i++)
        if (ta_path_read("C:\\TA\\TOTALA1.HPI", out, sizeof out) != 0)
            break;
    hit = (now_ms() - t0) / 2000.0;
    printf("lookup: %.1f us for a name in no root, %.1f us for a name in another letter case\n", miss * 1000.0,
           hit * 1000.0);
    return 0;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "";

    setvbuf(stdout, NULL, _IOLBF, 0);
    if (strcmp(mode, "setup") == 0)
        return do_setup();
    if (strcmp(mode, "main") == 0)
        return do_main();
    if (strcmp(mode, "settings2") == 0)
        return do_settings2();
    if (strcmp(mode, "movies") == 0)
        return do_movies();
    if (strcmp(mode, "readonly") == 0)
        return do_readonly();
    if (strcmp(mode, "roots") == 0 && argc == 4)
        return do_roots(argv[2], argv[3]);
    if (strcmp(mode, "list") == 0)
        return do_list();
    printf("usage: test_sys setup|main|settings2|movies|readonly|roots D H|list\n");
    return 2;
}
