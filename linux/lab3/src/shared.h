#ifndef LAB3_SHARED_H
#define LAB3_SHARED_H

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <sys/types.h>
#include <unistd.h>

enum class Command { number, finish };
enum class Reply { pending, ready, next, stop };

struct SharedData {
    std::atomic<Command> command;
    std::atomic<int> number;
    std::atomic<Reply> reply;
};

static_assert(std::atomic<Command>::is_always_lock_free);
static_assert(std::atomic<Reply>::is_always_lock_free);
static_assert(std::atomic<int>::is_always_lock_free);

// Signals only announce updates. The command, number and reply live in the mapping.
inline bool notify(pid_t peer)
{
    if (kill(peer, SIGUSR1) == -1) {
        std::perror("kill(SIGUSR1)");
        return false;
    }
    return true;
}

inline bool wait_for_update(const sigset_t& signals, pid_t peer)
{
    for (;;) {
        siginfo_t info{};
        const int signal = sigwaitinfo(&signals, &info);
        if (signal == -1) {
            if (errno == EINTR) {
                continue;
            }
            std::perror("sigwaitinfo");
            return false;
        }
        if (info.si_pid != peer) {
            continue;
        }
        if (signal == SIGUSR1) {
            return true;
        }
        if (signal == SIGCHLD &&
            (info.si_code == CLD_EXITED || info.si_code == CLD_KILLED ||
             info.si_code == CLD_DUMPED)) {
            std::fputs("Child exited during the exchange.\n", stderr);
            return false;
        }
    }
}

#endif
