#include "app.h"
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <unistd.h>

/* Use a private full-duplex channel. The Wi-Fi PSK and the SFTP password
 * never enter the process arguments, environment or a shared status file. */
pid_t start_child(const char *name, const char *arg, int *fd)
{
    char path[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (n < 0 || (size_t)n >= sizeof(path) - 1)
        return -1;
    path[n] = 0;
    char *file = strrchr(path, '/');
    if (!file || (size_t)(file + 1 - path) + strlen(name) >= sizeof(path))
        return -1;
    strcpy(file + 1, name);
    int sock[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sock))
        return -1;
    if (fcntl(sock[0], F_SETFL, O_NONBLOCK)) {
        close(sock[0]);
        close(sock[1]);
        return -1;
    }
    pid_t parent = getpid();
    pid_t child = fork();
    if (child == 0) {
        if (setpgid(0, 0) || prctl(PR_SET_PDEATHSIG, SIGTERM) ||
            getppid() != parent || dup2(sock[1], 0) < 0 || dup2(sock[1], 1) < 0)
            _exit(127);
        signal(SIGTERM, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        /* Close inherited framebuffer, touch and launcher descriptors. */
        long maxfd = sysconf(_SC_OPEN_MAX);
        if (maxfd < 0) maxfd = 1024;
        for (int i = 3; i < maxfd; i++)
            close(i);
        if (arg)
            execl(path, name, arg, (char *)NULL);
        else
            execl("/bin/sh", "sh", path, (char *)NULL);
        _exit(127);
    }
    close(sock[1]);
    if (child < 0) {
        close(sock[0]);
        return -1;
    }
    setpgid(child, child);
    *fd = sock[0];
    return child;
}

