#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

#include "protocol.h"

using namespace std;

[[noreturn]] static void run_child(int input[2], int replies[2], const char *filename)
{
    close(input[1]);
    close(replies[0]);
    if (dup2(input[0], STDIN_FILENO) == -1 ||
        dup2(replies[1], STDOUT_FILENO) == -1) {
        perror("dup2");
        _exit(EXIT_FAILURE);
    }
    if (input[0] != STDIN_FILENO && input[0] != STDOUT_FILENO) {
        close(input[0]);
    }
    if (replies[1] > STDERR_FILENO) {
        close(replies[1]);
    }
    execl("./child", "child", filename, static_cast<char *>(nullptr));
    perror("./child");
    _exit(EXIT_FAILURE);
}

static int exchange(FILE *commands, FILE *replies)
{
    if (fgetc(replies) != READY) {
        fprintf(stderr, "Child did not signal readiness.\n");
        return EXIT_FAILURE;
    }

    string line;
    for (;;) {
        if (isatty(STDIN_FILENO)) {
            cout << "Enter an integer: " << flush;
        }
        if (!getline(cin, line)) {
            if (cin.eof() && !cin.bad()) {
                return EXIT_SUCCESS;
            }
            cerr << "Could not read input.\n";
            return EXIT_FAILURE;
        }

        if (fwrite(line.data(), 1, line.size(), commands) != line.size() ||
            fputc('\n', commands) == EOF ||
            fflush(commands) == EOF) {
            perror("Writing to child");
            return EXIT_FAILURE;
        }

        switch (fgetc(replies)) {
        case CONTINUE:
            break;
        case INVALID:
            fprintf(stderr, "Expected one integer in the signed int range.\n");
            break;
        case STOP:
            return EXIT_SUCCESS;
        default:
            fprintf(stderr, "Child did not send a valid reply.\n");
            return EXIT_FAILURE;
        }
    }
}

int main()
{
    string filename;
    if (isatty(STDIN_FILENO)) {
        cout << "Enter the output file name: " << flush;
    }
    if (!getline(cin, filename) || filename.find('\0') != string::npos) {
        fprintf(stderr, "Expected an output file name on the first line.\n");
        return EXIT_FAILURE;
    }
    if (!filename.empty() && filename.back() == '\r') {
        filename.pop_back();
    }
    if (filename.empty()) {
        fprintf(stderr, "Output file name is empty.\n");
        return EXIT_FAILURE;
    }

    struct sigaction action {};
    action.sa_handler = SIG_IGN;
    if (sigemptyset(&action.sa_mask) == -1 || sigaction(SIGPIPE, &action, nullptr) == -1) {
        perror("Configuring SIGPIPE");
        return EXIT_FAILURE;
    }

    int input[2], replies[2];
    if (pipe(input) == -1) {
        perror("Creating command pipe");
        return EXIT_FAILURE;
    }
    if (pipe(replies) == -1) {
        perror("Creating reply pipe");
        close(input[0]);
        close(input[1]);
        return EXIT_FAILURE;
    }

    pid_t child = fork();
    if (child == 0) {
        run_child(input, replies, filename.c_str());
    }
    if (child == -1) {
        perror("fork");
        close(input[0]);
        close(replies[1]);
        close(input[1]);
        close(replies[0]);
        return EXIT_FAILURE;
    }
    close(input[0]);
    close(replies[1]);

    int result = EXIT_FAILURE;
    FILE *commands = fdopen(input[1], "w");
    if (commands == nullptr) {
        perror("Opening command stream");
        close(input[1]);
    }
    FILE *responses = fdopen(replies[0], "r");
    if (responses == nullptr) {
        perror("Opening reply stream");
        close(replies[0]);
    }
    if (commands != nullptr && responses != nullptr) {
        result = exchange(commands, responses);
    }
    if (commands != nullptr && fclose(commands) == EOF) {
        perror("Closing command stream");
        result = EXIT_FAILURE;
    }
    if (responses != nullptr) {
        fclose(responses);
    }

    int status;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited == -1 && errno == EINTR);
    if (waited == -1) {
        perror("waitpid");
        return EXIT_FAILURE;
    }
    if (WIFSIGNALED(status)) {
        fprintf(stderr, "Child terminated by signal %d.\n", WTERMSIG(status));
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == EXIT_SUCCESS
        ? result : EXIT_FAILURE;
}
