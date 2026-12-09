#include "shared.h"

#include <cctype>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>

using namespace std;

static bool parse_number(const string& line, int& number)
{
    const char* start = line.c_str();
    char* end;
    errno = 0;
    const long value = strtol(start, &end, 10);
    if (end == start || errno == ERANGE ||
        value < numeric_limits<int>::min() ||
        value > numeric_limits<int>::max()) {
        return false;
    }
    while (isspace(static_cast<unsigned char>(*end))) {
        ++end;
    }
    if (end != start + line.size()) {
        return false;
    }
    number = static_cast<int>(value);
    return true;
}

static bool exchange(SharedData& data, pid_t child, const sigset_t& signals)
{
    if (!wait_for_update(signals, child) || data.reply != Reply::ready) {
        return false;
    }

    string line;
    for (;;) {
        if (isatty(STDIN_FILENO)) {
            cout << "Enter an integer: " << flush;
        }
        if (!getline(cin, line)) {
            if (!cin.eof() || cin.bad()) {
                cerr << "Could not read input.\n";
                return false;
            }
            break;
        }
        int number;
        if (!parse_number(line, number)) {
            cerr << "Expected one integer in the signed int range.\n";
            continue;
        }

        data.number = number;
        data.command = Command::number;
        if (!notify(child) || !wait_for_update(signals, child)) {
            return false;
        }
        if (data.reply == Reply::stop) {
            break;
        }
    }
    data.command = Command::finish;
    return notify(child);
}

static bool run(SharedData& data, int fd, const string& filename)
{
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGUSR1);
    sigaddset(&signals, SIGCHLD);
    if (sigprocmask(SIG_BLOCK, &signals, nullptr) == -1) {
        perror("sigprocmask");
        return false;
    }
    struct sigaction action {};
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGCHLD, &action, nullptr) == -1 ||
        sigaction(SIGUSR1, &action, nullptr) == -1) {
        perror("sigaction");
        return false;
    }

    const auto descriptor = to_string(fd);
    const pid_t parent = getpid();
    const pid_t child = fork();
    if (child == -1) {
        perror("fork");
        return false;
    }
    if (child == 0) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) == -1) {
            perror("prctl(PR_SET_PDEATHSIG)");
            _exit(EXIT_FAILURE);
        }
        if (getppid() != parent) {
            _exit(EXIT_FAILURE);
        }
        execl("./child", "child", filename.c_str(), descriptor.c_str(),
              static_cast<char*>(nullptr));
        perror("./child");
        _exit(EXIT_FAILURE);
    }

    const bool exchanged = exchange(data, child, signals);
    if (!exchanged && kill(child, SIGKILL) == -1 && errno != ESRCH) {
        perror("kill(SIGKILL)");
    }
    int status;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited == -1 && errno == EINTR);
    if (waited == -1) {
        perror("waitpid");
        return false;
    }
    if (exchanged && WIFSIGNALED(status)) {
        cerr << "Child terminated by signal " << WTERMSIG(status) << ".\n";
    }
    return exchanged && WIFEXITED(status) && WEXITSTATUS(status) == EXIT_SUCCESS;
}

int main()
{
    if (isatty(STDIN_FILENO)) {
        cout << "Enter the output file name: " << flush;
    }
    string filename;
    if (!getline(cin, filename) || filename.find('\0') != string::npos) {
        cerr << "Expected an output file name on the first line.\n";
        return EXIT_FAILURE;
    }
    if (!filename.empty() && filename.back() == '\r') {
        filename.pop_back();
    }
    if (filename.empty()) {
        cerr << "Output file name is empty.\n";
        return EXIT_FAILURE;
    }

    const int fd = memfd_create("lab3", 0);
    if (fd == -1) {
        perror("memfd_create");
        return EXIT_FAILURE;
    }
    if (ftruncate(fd, sizeof(SharedData)) == -1) {
        perror("ftruncate");
        close(fd);
        return EXIT_FAILURE;
    }
    void* mapping = mmap(nullptr, sizeof(SharedData), PROT_READ | PROT_WRITE,
                         MAP_SHARED, fd, 0);
    if (mapping == MAP_FAILED) {
        perror("mmap");
        close(fd);
        return EXIT_FAILURE;
    }
    auto* data = new (mapping) SharedData{};
    bool success = run(*data, fd, filename);
    if (munmap(mapping, sizeof(SharedData)) == -1) {
        perror("munmap");
        success = false;
    }
    if (close(fd) == -1) {
        perror("close");
        success = false;
    }
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
