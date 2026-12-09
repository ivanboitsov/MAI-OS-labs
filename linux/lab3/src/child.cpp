#include "shared.h"

#include <charconv>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sys/mman.h>
#include <sys/stat.h>

using namespace std;

static bool is_prime(int number)
{
    if (number < 2) {
        return false;
    }
    for (int divisor = 2; divisor <= number / divisor; ++divisor) {
        if (number % divisor == 0) {
            return false;
        }
    }
    return true;
}

static bool process(SharedData& data, const char* filename)
{
    const pid_t parent = getppid();
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGUSR1);
    if (sigprocmask(SIG_BLOCK, &signals, nullptr) == -1) {
        perror("sigprocmask");
        return false;
    }
    ofstream output(filename, ios::app);
    if (!output) {
        perror(filename);
        return false;
    }

    data.reply = Reply::ready;
    if (!notify(parent)) {
        return false;
    }
    while (wait_for_update(signals, parent)) {
        if (data.command == Command::finish) {
            output.close();
            if (!output) {
                perror("Closing output file");
                return false;
            }
            return true;
        }
        const int number = data.number;
        if (number < 0 || is_prime(number)) {
            data.reply = Reply::stop;
        } else {
            if (number > 1 && !(output << number << '\n' << flush)) {
                perror("Writing output file");
                return false;
            }
            data.reply = Reply::next;
        }
        if (!notify(parent)) {
            return false;
        }
    }
    return false;
}

int main(int argc, char* argv[])
{
    if (argc != 3) {
        cerr << "Usage: " << argv[0] << " OUTPUT_FILE MAPPING_FD\n";
        return EXIT_FAILURE;
    }
    int fd;
    const char* end = argv[2] + strlen(argv[2]);
    const auto parsed = from_chars(argv[2], end, fd);
    if (parsed.ec != errc{} || parsed.ptr != end || fd < 0) {
        cerr << "Invalid mapping descriptor.\n";
        return EXIT_FAILURE;
    }
    struct stat file_info {};
    if (fstat(fd, &file_info) == -1) {
        perror("fstat");
        return EXIT_FAILURE;
    }
    if (!S_ISREG(file_info.st_mode) ||
        file_info.st_size < static_cast<off_t>(sizeof(SharedData))) {
        cerr << "Invalid mapping size or file type.\n";
        return EXIT_FAILURE;
    }
    void* mapping = mmap(nullptr, sizeof(SharedData), PROT_READ | PROT_WRITE,
                         MAP_SHARED, fd, 0);
    if (mapping == MAP_FAILED) {
        perror("mmap");
        return EXIT_FAILURE;
    }
    bool success = false;
    if (close(fd) == -1) {
        perror("close");
    } else {
        success = process(*static_cast<SharedData*>(mapping), argv[1]);
    }
    if (munmap(mapping, sizeof(SharedData)) == -1) {
        perror("munmap");
        success = false;
    }
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
