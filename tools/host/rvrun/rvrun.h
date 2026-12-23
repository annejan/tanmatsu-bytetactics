/* SPDX-License-Identifier: MIT */
/* The functions the game calls outside itself, by number. run.sh writes it. */
struct native {
    const char *name;
    void *entry;
    char kind;      /* how to pass the arguments: native_call() in rvrun.c */
    int fixed;
};
extern const struct native natives[];
