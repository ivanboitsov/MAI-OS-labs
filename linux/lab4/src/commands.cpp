#include "commands.h"

#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>

using namespace std;

int run_commands(Functions& functions, const function<void()>& switch_library)
{
    cout << setprecision(numeric_limits<float>::max_digits10);
    string line;
    while (getline(cin, line)) {
        istringstream input(line);
        string command;
        if (!(input >> command)) {
            continue;
        }

        float result;
        string extra;
        float a, b, step;
        int x;
        if (command == "0" && !(input >> extra)) {
            if (switch_library) {
                switch_library();
            } else {
                cerr << "Command 0 is available in the runtime loader.\n";
            }
            continue;
        }
        if (command == "1" && (input >> a >> b >> step) && !(input >> extra)) {
            result = functions.integral(a, b, step);
        } else if (command == "2" && (input >> x) && !(input >> extra)) {
            result = functions.approximate_e(x);
        } else {
            cerr << "Expected: 1 A B step, 2 x, or 0 (runtime loader).\n";
            continue;
        }
        if (isfinite(result)) {
            cout << result << '\n';
        } else {
            cerr << "Arguments are outside the function's supported domain.\n";
        }
    }
    if (!cin.eof() || cin.bad()) {
        cerr << "Could not read input.\n";
        return 1;
    }
    return 0;
}
