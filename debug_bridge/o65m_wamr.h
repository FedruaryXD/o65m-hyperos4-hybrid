#ifndef O65M_WAMR_H
#define O65M_WAMR_H

#include <stddef.h>
#include <stdint.h>

/* o65m 3.110.078, env imports. In bounds-checked WAMR, '*' and '$' can
 * translate guest offset zero to the linear-memory base. See Feedback #39. */
extern int64_t time(int64_t *tloc); /* (*)I */
extern int posix_spawn(int *pid, const char *path, void *file_actions,
                       void *attrp, char *const argv[], char *const envp[]); /* (*$**$$)i */

static inline int64_t o65m_time_now(void) {
    int64_t seconds;
    return time(&seconds);
}

static inline int o65m_spawn_shell(int *pid) {
    /* The wrapper translates only the outer pointers. NuttX reads the
     * actions head and attribute fields through offset 0x10 (one word).
     * Keep both vectors empty so no guest pointer becomes a native string. */
    uint32_t actions = 0;
    uint32_t attrs[5] = {0};
    char *empty[] = {NULL};
    return posix_spawn(pid, "/bin/sh", &actions, attrs, empty, empty);
}

#endif
