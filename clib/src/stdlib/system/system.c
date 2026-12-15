#include <stdlib.h>
#include <errno.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

int system(const char *command) {
    pid_t pid;
    int status;
    struct sigaction sa_ign, sa_orig_int, sa_orig_quit;
    sigset_t block_mask, orig_mask;

    if (command == NULL) {
        return access("/bin/sh", X_OK) == 0 ? 1 : 0;
    }

    sigemptyset(&block_mask);
    sigaddset(&block_mask, SIGCHLD);
    sigprocmask(SIG_BLOCK, &block_mask, &orig_mask);

    sa_ign.sa_handler = SIG_IGN;
    sigemptyset(&sa_ign.sa_mask);
    sa_ign.sa_flags = 0;
    sigaction(SIGINT, &sa_ign, &sa_orig_int);
    sigaction(SIGQUIT, &sa_ign, &sa_orig_quit);

    pid = fork();
    if (pid < 0) {
        sigaction(SIGINT, &sa_orig_int, NULL);
        sigaction(SIGQUIT, &sa_orig_quit, NULL);
        sigprocmask(SIG_SETMASK, &orig_mask, NULL);
        return -1;
    }

    if (pid == 0) {
        const char *argv[] = { "sh", "-c", command, NULL };

        sigaction(SIGINT, &sa_orig_int, NULL);
        sigaction(SIGQUIT, &sa_orig_quit, NULL);
        sigprocmask(SIG_SETMASK, &orig_mask, NULL);

        execve("/bin/sh", (char *const *)argv, environ);
        _exit(127);
    }

    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            status = -1;
            break;
        }
    }

    sigaction(SIGINT, &sa_orig_int, NULL);
    sigaction(SIGQUIT, &sa_orig_quit, NULL);
    sigprocmask(SIG_SETMASK, &orig_mask, NULL);

    return status;
}
