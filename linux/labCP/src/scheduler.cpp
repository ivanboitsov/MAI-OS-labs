#include "dag.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstring>
#include <iostream>
#include <list>
#include <map>
#include <set>
#include <spawn.h>
#include <stdexcept>
#include <string_view>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace std;

extern char** environ;

static void check_error(int error, const string& operation)
{
    if (error != 0) {
        throw runtime_error(operation + ": " + strerror(error));
    }
}

class SpawnAttributes {
    posix_spawnattr_t attributes_;

public:
    SpawnAttributes()
    {
        check_error(posix_spawnattr_init(&attributes_), "posix_spawnattr_init");
        try {
            sigset_t empty, defaults;
            sigemptyset(&empty);
            sigemptyset(&defaults);
            sigaddset(&defaults, SIGINT);
            sigaddset(&defaults, SIGTERM);
            sigaddset(&defaults, SIGCHLD);
            check_error(posix_spawnattr_setsigmask(&attributes_, &empty), "set child signal mask");
            check_error(posix_spawnattr_setsigdefault(&attributes_, &defaults), "set child signal defaults");
            check_error(posix_spawnattr_setpgroup(&attributes_, 0), "set child process group");
            check_error(posix_spawnattr_setflags(
                &attributes_, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK |
                              POSIX_SPAWN_SETSIGDEF), "set spawn flags");
        } catch (...) {
            posix_spawnattr_destroy(&attributes_);
            throw;
        }
    }

    ~SpawnAttributes() { posix_spawnattr_destroy(&attributes_); }
    const posix_spawnattr_t* get() const { return &attributes_; }
};

static void stop_group(pid_t pid)
{
    if (kill(-pid, SIGKILL) == -1 && errno != ESRCH) {
        cerr << "Could not stop process group " << pid << ": " << strerror(errno) << '\n';
    }
}

static void reap_group(pid_t group)
{
    for (;;) {
        if (waitpid(-group, nullptr, 0) == -1 && errno != EINTR) {
            break;
        }
    }
}

class Scheduler {
    const vector<Job>& jobs_;
    const size_t limit_;
    vector<size_t> remaining_;
    list<size_t> ready_;
    map<pid_t, size_t> running_;
    set<string> locked_;
    size_t completed_ = 0;
    SpawnAttributes attributes_;
    sigset_t signals_;
    sigset_t interrupts_;

    void start(size_t index)
    {
        const auto& job = jobs_[index];
        vector<char*> arguments;
        for (const auto& argument : job.command) {
            arguments.push_back(const_cast<char*>(argument.c_str()));
        }
        arguments.push_back(nullptr);
        pid_t pid;
        check_error(posix_spawnp(&pid, arguments.front(), nullptr, attributes_.get(),
                                 arguments.data(), environ), job.id + ": could not start");
        try {
            running_.emplace(pid, index);
        } catch (...) {
            stop_group(pid);
            reap_group(pid);
            throw;
        }
        if (!job.mutex.empty()) {
            locked_.insert(job.mutex);
        }
        cout << "[start] " << job.id << " pid=" << pid << '\n';
    }

    void reap()
    {
        for (;;) {
            siginfo_t info{};
            if (waitid(P_ALL, 0, &info, WEXITED | WNOHANG | WNOWAIT) == -1) {
                if (errno == EINTR) {
                    continue;
                }
                if (errno == ECHILD) {
                    return;
                }
                check_error(errno, "waitid");
            }
            const pid_t pid = info.si_pid;
            if (pid == 0) {
                return;
            }
            const auto position = running_.find(pid);
            if (position != running_.end()) {
                // Keep the leader's PID reserved until its process group has been signalled.
                stop_group(pid);
            }
            int status;
            pid_t waited;
            do {
                waited = waitpid(pid, &status, 0);
            } while (waited == -1 && errno == EINTR);
            if (waited == -1) {
                check_error(errno, "waitpid");
            }
            if (position == running_.end()) {
                continue;
            }
            const auto& job = jobs_[position->second];
            running_.erase(position);
            reap_group(pid);
            if (WIFSIGNALED(status)) {
                throw runtime_error(job.id + ": terminated by signal " +
                                         to_string(WTERMSIG(status)));
            }
            if (WEXITSTATUS(status) != 0) {
                throw runtime_error(job.id + ": exit status " + to_string(WEXITSTATUS(status)));
            }
            locked_.erase(job.mutex);
            ++completed_;
            cout << "[done] " << job.id << '\n';
            for (const auto next : job.successors) {
                if (--remaining_[next] == 0) {
                    ready_.push_back(next);
                }
            }
        }
    }

    static void handle_signal(int signal)
    {
        if (signal == SIGINT || signal == SIGTERM) {
            throw runtime_error("Interrupted by signal " + to_string(signal));
        }
    }

public:
    Scheduler(const vector<Job>& jobs, size_t limit) : jobs_(jobs), limit_(limit)
    {
        for (size_t index = 0; index < jobs_.size(); ++index) {
            remaining_.push_back(jobs_[index].dependencies.size());
            if (remaining_.back() == 0) {
                ready_.push_back(index);
            }
        }
        if (prctl(PR_SET_CHILD_SUBREAPER, 1) == -1) {
            check_error(errno, "PR_SET_CHILD_SUBREAPER");
        }
        sigemptyset(&interrupts_);
        sigaddset(&interrupts_, SIGINT);
        sigaddset(&interrupts_, SIGTERM);
        signals_ = interrupts_;
        sigaddset(&signals_, SIGCHLD);
        if (sigprocmask(SIG_BLOCK, &signals_, nullptr) == -1) {
            check_error(errno, "sigprocmask");
        }
        struct sigaction action {};
        action.sa_handler = SIG_DFL;
        sigemptyset(&action.sa_mask);
        if (sigaction(SIGCHLD, &action, nullptr) == -1 ||
            sigaction(SIGINT, &action, nullptr) == -1 ||
            sigaction(SIGTERM, &action, nullptr) == -1) {
            check_error(errno, "sigaction");
        }
    }

    ~Scheduler()
    {
        for (const auto& entry : running_) {
            stop_group(entry.first);
        }
        for (const auto& entry : running_) {
            reap_group(entry.first);
        }
    }

    void run()
    {
        while (completed_ < jobs_.size()) {
            const timespec now{};
            const int interrupt = sigtimedwait(&interrupts_, nullptr, &now);
            if (interrupt == -1 && errno != EAGAIN && errno != EINTR) {
                check_error(errno, "sigtimedwait");
            }
            handle_signal(interrupt);
            reap();
            if (completed_ == jobs_.size()) {
                break;
            }
            if (running_.size() < limit_) {
                const auto next = find_if(ready_.begin(), ready_.end(), [&](size_t index) {
                    return !locked_.count(jobs_[index].mutex);
                });
                if (next != ready_.end()) {
                    start(*next);
                    ready_.erase(next);
                    continue;
                }
            }
            if (running_.empty()) {
                throw runtime_error("No runnable jobs");
            }
            const int signal = sigwaitinfo(&signals_, nullptr);
            if (signal == -1 && errno != EINTR) {
                check_error(errno, "sigwaitinfo");
            }
            handle_signal(signal);
        }
    }
};

static size_t parse_limit(string_view text)
{
    size_t limit = 0;
    const auto end = text.data() + text.size();
    const auto result = from_chars(text.data(), end, limit);
    if (result.ec != errc{} || result.ptr != end || limit == 0) {
        throw invalid_argument("--max-jobs must be a positive integer");
    }
    return limit;
}

int main(int argc, char* argv[])
{
    if (!(argc == 2 || (argc == 3 && string_view(argv[2]) == "--check") ||
          (argc == 4 && string_view(argv[2]) == "--max-jobs"))) {
        cerr << "Usage: scheduler CONFIG [--check | --max-jobs N]\n";
        return 1;
    }
    try {
        const auto limit = argc == 4 ? parse_limit(argv[3]) : 4;
        const auto config = filesystem::absolute(argv[1]);
        const auto jobs = load_dag(config);
        if (argc == 3) {
            cout << "Valid DAG: " << jobs.size() << " jobs\n";
            return 0;
        }
        filesystem::current_path(config.parent_path());
        cout << unitbuf;
        Scheduler scheduler(jobs, limit);
        scheduler.run();
        cout << "DAG completed: " << jobs.size() << " jobs\n";
        return 0;
    } catch (const exception& error) {
        cerr << "DAG failed: " << error.what() << '\n';
        return 1;
    }
}
