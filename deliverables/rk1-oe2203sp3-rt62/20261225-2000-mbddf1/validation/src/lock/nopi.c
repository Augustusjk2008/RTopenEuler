// nopi COMMAND...: run a program on a kernel that seems to have no priority-inheritance futexes
// (every FUTEX_*_PI operation returns ENOSYS, as on a kernel built without them).
#include <errno.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/futex.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
int main(int argc, char** argv) {
    static const unsigned pi[] = {FUTEX_LOCK_PI, FUTEX_UNLOCK_PI, FUTEX_TRYLOCK_PI, FUTEX_WAIT_REQUEUE_PI, FUTEX_CMP_REQUEUE_PI, 13 /* FUTEX_LOCK_PI2 */};
    enum { N = sizeof pi / sizeof pi[0] };
    struct sock_filter f[5 + N + 2]; int k = 0;
    if (argc < 2) return 2;
    f[k++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
    f[k++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_futex, 0, 2 + N);
    f[k++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1]));
    f[k++] = (struct sock_filter)BPF_STMT(BPF_ALU | BPF_AND | BPF_K, 127);
    for (int i = 0; i < N; ++i) f[k++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, pi[i], N - i, 0);
    f[k++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    f[k++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS);
    struct sock_fprog p = {(unsigned short)k, f};
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &p)) { perror("seccomp"); return 3; }
    unsigned w = 0;
    if (syscall(SYS_futex, &w, FUTEX_UNLOCK_PI, 0, 0, 0, 0) != -1 || errno != ENOSYS) { fprintf(stderr, "the filter does not work\n"); return 4; }
    if (syscall(SYS_futex, &w, FUTEX_WAKE, 1, 0, 0, 0) != 0) { fprintf(stderr, "the filter blocks too much\n"); return 5; }
    execvp(argv[1], argv + 1); perror(argv[1]); return 127;
}
