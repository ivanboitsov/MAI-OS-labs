#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

#include "protocol.h"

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

static bool parse_number(const string &line, int &number)
{
    const char *start = line.c_str();
    char *end;
    errno = 0;
    long value = strtol(start, &end, 10);
    if (end == start || errno == ERANGE || value < INT_MIN || value > INT_MAX) {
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

static bool send_reply(Reply reply)
{
    if (fputc(reply, stdout) == EOF || fflush(stdout) == EOF) {
        perror("Writing reply");
        return false;
    }
    return true;
}

static int process_commands(ofstream &output)
{
    if (!send_reply(READY)) {
        return EXIT_FAILURE;
    }
    string line;
    while (getline(cin, line)) {
        int number;
        Reply reply = CONTINUE;
        if (!parse_number(line, number)) {
            reply = INVALID;
        } else if (number < 0 || is_prime(number)) {
            reply = STOP;
        } else if (number > 1 && !(output << number << '\n' << flush)) {
            perror("Writing output file");
            return EXIT_FAILURE;
        }
        if (!send_reply(reply)) {
            return EXIT_FAILURE;
        }
        if (reply == STOP) {
            return EXIT_SUCCESS;
        }
    }
    if (cin.eof() && !cin.bad()) {
        return EXIT_SUCCESS;
    }
    cerr << "Could not read command.\n";
    return EXIT_FAILURE;
}

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s OUTPUT_FILE\n", argv[0]);
        return EXIT_FAILURE;
    }
    ofstream output(argv[1], ios::app);
    if (!output) {
        perror(argv[1]);
        return EXIT_FAILURE;
    }
    int result = process_commands(output);
    output.close();
    if (result == EXIT_SUCCESS && !output) {
        perror("Closing output file");
        return EXIT_FAILURE;
    }
    return result;
}
