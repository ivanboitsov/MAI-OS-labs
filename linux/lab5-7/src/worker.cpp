#include "messaging.h"

#include <cstdint>
#include <iostream>
#include <sstream>

using namespace std;

static string execute(char command, istringstream& arguments)
{
    if (command == 'P') {
        return "pong";
    }
    int count;
    if (command != 'S' || !(arguments >> count) || count < 1 || count > 108) {
        return "error";
    }
    int64_t sum = 0;
    for (int index = 0, value; index < count; ++index) {
        if (!(arguments >> value)) {
            return "error";
        }
        sum += value;
    }
    return to_string(sum);
}

int main(int argc, char* argv[])
{
    if (argc != 4) {
        cerr << "Usage: worker DIRECTORY ADDRESS PARENT_ADDRESS\n";
        return 1;
    }
    try {
        Messaging messaging(argv[1], argv[2]);
        for (;;) {
            const string message = messaging.receive();
            istringstream input(message);
            char type;
            unsigned hops;
            if (!(input >> type)) {
                continue;
            }
            if (type == 'R') {
                messaging.send(argv[3], message);
            } else if (type == 'Q' && (input >> hops)) {
                if (hops > 0) {
                    int next;
                    if (input >> next) {
                        string tail;
                        getline(input, tail);
                        messaging.send(node_address(next), "Q " + to_string(hops - 1) + tail);
                    }
                } else {
                    uint64_t request;
                    char command;
                    if (input >> request >> command) {
                        const auto result = execute(command, input);
                        messaging.send(argv[3], "R " + to_string(request) + " " + result);
                    }
                }
            }
        }
    } catch (const exception& error) {
        cerr << "Worker " << argv[2] << ": " << error.what() << '\n';
        return 1;
    }
}
