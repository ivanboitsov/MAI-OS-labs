#include "commands.h"

using namespace std;

int main()
{
    Functions functions{&SinIntegral, &E};
    return run_commands(functions);
}
