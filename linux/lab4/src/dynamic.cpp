#include "commands.h"

#include <dlfcn.h>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

using namespace std;

static void close_library(void* handle)
{
    if (dlclose(handle) != 0) {
        cerr << "dlclose: " << dlerror() << '\n';
    }
}

using Library = unique_ptr<void, decltype(&close_library)>;

static Library load_library(const string& path)
{
    Library library(dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL), &close_library);
    if (!library) {
        throw runtime_error(dlerror());
    }
    return library;
}

template <typename Function>
static Function load_symbol(const Library& library, const char* name)
{
    dlerror();
    void* address = dlsym(library.get(), name);
    if (const char* error = dlerror()) {
        throw runtime_error(error);
    }
    return reinterpret_cast<Function>(address);
}

static Functions load_functions(const Library& library)
{
    return {load_symbol<decltype(&SinIntegral)>(library, "SinIntegral"),
            load_symbol<decltype(&E)>(library, "E")};
}

int main(int argc, char* argv[])
{
    if (argc != 1 && argc != 3) {
        cerr << "Usage: " << argv[0] << " [LIBRARY_1 LIBRARY_2]\n";
        return 1;
    }
    const string paths[] = {
        argc == 3 ? argv[1] : "./build/librectangles.so",
        argc == 3 ? argv[2] : "./build/libtrapezoids.so"
    };

    try {
        int current = 0;
        auto library = load_library(paths[current]);
        auto functions = load_functions(library);
        auto switch_library = [&] {
            const int next = 1 - current;
            try {
                auto replacement = load_library(paths[next]);
                functions = load_functions(replacement);
                library.swap(replacement);
                current = next;
                cerr << "Loaded " << paths[current] << '\n';
            } catch (const runtime_error& error) {
                cerr << "Could not switch library: " << error.what() << '\n';
            }
        };
        return run_commands(functions, switch_library);
    } catch (const runtime_error& error) {
        cerr << "Could not load library: " << error.what() << '\n';
        return 1;
    }
}
