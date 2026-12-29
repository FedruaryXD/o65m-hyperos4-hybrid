/* Exercise HRV startup using only mock o65m imports. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define main hrv_main
#define time mock_time
#define open mock_open
#define read mock_read
#define write mock_write
#define close mock_close
#define unlink mock_unlink
#define poll mock_poll
#define usleep mock_usleep
#define socket mock_socket
#define connect mock_connect
#define send mock_send
#define recv mock_recv
#define inet_addr mock_inet_addr
#define setsockopt mock_setsockopt
#include "../debug_bridge/hrv_daemon.c"
#undef main

_Static_assert(sizeof(struct sensor_ppgd_s) == 24, "PPG stride");
_Static_assert(sizeof(struct sensor_accel_s) == 24, "accel stride");
_Static_assert(sizeof(struct sensor_temp_s) == 16, "temperature stride");
_Static_assert(sizeof(struct algo_u64_u32_s) == 16, "screen stride");
_Static_assert(sizeof(struct nuttx_timeval_s) == 16, "timeout size");

static int clock_calls, migrated, live_written;
static int64_t now;

int64_t mock_time(int64_t *slot) {
    assert(slot && (uintptr_t)slot % _Alignof(int64_t) == 0);
    clock_calls++;
    *slot = now;
    return now;
}

int mock_open(const char *path, int flags, void *mode) {
    if (flags & O_CREAT) {
        assert(mode && *(int *)mode == 0644);
        if (strcmp(path, HIST_PATH) == 0) {
            migrated++;
            return 11;
        }
        assert(strcmp(path, LIVE_PATH) == 0);
        return 12;
    }
    if (strcmp(path, LEGACY_HIST_PATH) == 0) return 10;
    if (strcmp(path, KILL_PATH) == 0) return 13;
    return -1;
}

int mock_read(int fd, void *buf, uint32_t count) {
    (void)buf;
    (void)count;
    assert(fd == 10);
    return 0;
}

int mock_write(int fd, const void *buf, uint32_t count) {
    static char text[545];
    assert(fd == 12 && count < sizeof(text));
    memcpy(text, buf, count);
    text[count] = '\0';
    assert(strstr(text, "\"ts\":4294967297}") != NULL);
    live_written++;
    return (int)count;
}

int mock_close(int fd) { (void)fd; return 0; }
int mock_unlink(const char *path) { assert(strcmp(path, HRV_LOADING_PATH) == 0); return 0; }
int mock_poll(void *p, uint32_t n, int ms) { (void)p; (void)n; (void)ms; return -1; }
int mock_usleep(uint32_t us) { (void)us; return 0; }
int mock_socket(int d, int t, int p) { (void)d; (void)t; (void)p; return -1; }
int mock_connect(int s, const void *a, uint32_t n) { (void)s; (void)a; (void)n; return -1; }
int mock_send(int s, const void *b, uint32_t n, int f) {
    (void)s; (void)b; (void)n; (void)f; return -1;
}
int mock_recv(int s, void *b, uint32_t n, int f) {
    (void)s; (void)b; (void)n; (void)f; return -1;
}
int mock_setsockopt(int s, int l, int o, const void *v, uint32_t n) {
    (void)s; (void)l; (void)o; (void)v; (void)n; return -1;
}
uint32_t mock_inet_addr(const char *ip) { (void)ip; return UINT32_MAX; }

int main(void) {
    now = 0x6b33ad25;
    assert(o65m_time_now() == now);
    now = -1;
    assert(o65m_time_now() == -1);
    now = INT64_C(4294967297);
    assert(hrv_main() == 0);
    assert(clock_calls == 3 && migrated == 1 && live_written == 1);
    puts("test_hrv_daemon: all tests passed");
    return 0;
}
