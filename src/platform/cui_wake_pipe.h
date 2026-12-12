/* A pending byte interrupts a POSIX window wait without touching the UI. */
#ifndef CUI_WAKE_PIPE_H
#define CUI_WAKE_PIPE_H

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <unistd.h>

/** Close both ends after the last worker has stopped. */
static void cui__wake_pipe_close(const int fds[2]) {
    close(fds[0]);
    close(fds[1]);
}

/** Open a nonblocking pipe that child processes do not inherit across exec. */
static bool cui__wake_pipe_open(int fds[2]) {
    if (pipe(fds) != 0) return false;
    for (int i = 0; i < 2; i++) {
        if (fcntl(fds[i], F_SETFL, O_NONBLOCK) < 0 || fcntl(fds[i], F_SETFD, FD_CLOEXEC) < 0) {
            cui__wake_pipe_close(fds);
            return false;
        }
    }
    return true;
}

/** Leave a pending byte even if the window has not started waiting. */
static void cui__wake_pipe_post(const int fds[2]) {
    char byte = 0;
    while (write(fds[1], &byte, 1) < 0 && errno == EINTR) {}
    /* A full pipe already has a pending wake. */
}

/** Consume pending bytes and report whether a worker woke the window. */
static bool cui__wake_pipe_drain(const int fds[2]) {
    char bytes[128];
    bool pending = false;
    for (;;) {
        ssize_t count = read(fds[0], bytes, sizeof bytes);
        if (count > 0) pending = true;
        else if (count == 0 || errno != EINTR) return pending;
    }
}

#endif
