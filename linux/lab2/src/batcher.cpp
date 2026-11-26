#include <algorithm>
#include <barrier>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <future>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <unistd.h>

using namespace std;

struct Stage {
    size_t half_block;
    size_t stride;
};

static vector<Stage> make_stages(size_t size)
{
    vector<Stage> stages;
    for (size_t half = 1; half < size; half *= 2) {
        for (size_t stride = half; stride > 0; stride /= 2) {
            stages.push_back({half, stride});
        }
    }
    return stages;
}

static void compare_pairs(vector<int>& values, Stage stage,
                          size_t worker, size_t threads)
{
    const auto block_size = 2 * stage.half_block;
    const auto stride = stage.stride;
    // Within each merge block, a group contains stride disjoint pairs.
    const auto first = stride % stage.half_block;
    const auto groups = (block_size - first) / (2 * stride);
    const auto pairs_per_block = groups * stride;
    const auto total_pairs = values.size() / block_size * pairs_per_block;
    const auto base_count = total_pairs / threads;
    const auto remainder = total_pairs % threads;
    const auto begin = worker * base_count + min(worker, remainder);
    const auto end = begin + base_count + (worker < remainder);

    for (auto pair = begin; pair < end; ++pair) {
        const auto in_block = pair % pairs_per_block;
        const auto left = pair / pairs_per_block * block_size + first
                        + 2 * stride * (in_block / stride) + in_block % stride;
        const auto right = left + stride;
        if (values[left] > values[right]) {
            swap(values[left], values[right]);
        }
    }
}

static void batcher_sort(vector<int>& values, size_t limit, bool inspect)
{
    const auto original_size = values.size();
    size_t padded_size = 1;
    while (padded_size < original_size) {
        padded_size *= 2;
    }
    if (original_size > 1) {
        values.resize(padded_size, numeric_limits<int>::max());
    }

    const auto stages = make_stages(padded_size);
    const auto threads = min(limit, max<size_t>(1, padded_size / 2));
    barrier phase_end(static_cast<ptrdiff_t>(threads));
    promise<bool> start;
    const auto ready = start.get_future().share();
    vector<jthread> workers;
    workers.reserve(threads - 1);

    auto run = [&](size_t worker) {
        for (const auto stage : stages) {
            compare_pairs(values, stage, worker, threads);
            // A later stage may access values changed by any worker here.
            if (threads > 1) {
                phase_end.arrive_and_wait();
            }
        }
    };

    try {
        for (size_t worker = 1; worker < threads; ++worker) {
            workers.emplace_back([&, worker] {
                if (ready.get()) {
                    run(worker);
                }
            });
        }
        if (inspect) {
            cerr << "PID=" << getpid() << " threads=" << threads << '\n';
            if (raise(SIGSTOP) != 0) {
                throw runtime_error("Could not stop the process for inspection");
            }
        }
    } catch (...) {
        // Release any threads already created without entering an incomplete barrier.
        start.set_value(false);
        throw;
    }
    start.set_value(true);
    run(0);
    workers.clear();
    values.resize(original_size);
}

template <typename Integer>
static Integer parse_integer(string_view text)
{
    Integer value{};
    const auto end = text.data() + text.size();
    const auto result = from_chars(text.data(), end, value);
    if (result.ec != errc{} || result.ptr != end) {
        throw invalid_argument("Invalid integer: " + string(text));
    }
    return value;
}

static vector<int> read_values()
{
    vector<int> values;
    for (string token; cin >> token;) {
        values.push_back(parse_integer<int>(token));
    }
    if (!cin.eof() || cin.bad()) {
        throw runtime_error("Could not read the input array");
    }
    return values;
}

static vector<int> generate_values(size_t size, string_view order)
{
    vector<int> values(size);
    mt19937 engine(42);
    uniform_int_distribution<int> distribution(-1000000, 1000000);
    for (int& value : values) {
        value = distribution(engine);
    }
    if (order == "sorted") {
        sort(values.begin(), values.end());
    } else if (order == "reverse") {
        sort(values.rbegin(), values.rend());
    } else if (order != "random") {
        throw invalid_argument("Expected random, sorted or reverse");
    }
    return values;
}

int main(int argc, char* argv[])
{
    try {
        if (argc < 3 || string_view(argv[1]) != "--threads") {
            throw invalid_argument("Expected --threads N");
        }
        const auto limit = parse_integer<size_t>(argv[2]);
        if (limit == 0) {
            throw invalid_argument("The thread limit must be positive");
        }
        if (argc == 6 && string_view(argv[3]) == "--benchmark") {
            auto values = generate_values(parse_integer<size_t>(argv[4]), argv[5]);
            auto expected = values;
            sort(expected.begin(), expected.end());
            const auto begin = chrono::steady_clock::now();
            batcher_sort(values, limit, false);
            const auto end = chrono::steady_clock::now();
            if (values != expected) {
                throw runtime_error("Sort result differs from sort");
            }
            const chrono::duration<double, milli> elapsed = end - begin;
            cout << elapsed.count() << '\n';
            return 0;
        }

        const bool inspect = argc == 4 && string_view(argv[3]) == "--inspect";
        if (argc != 3 && !inspect) {
            throw invalid_argument("Unknown arguments");
        }
        auto values = read_values();
        batcher_sort(values, limit, inspect);
        for (size_t index = 0; index < values.size(); ++index) {
            if (index != 0) {
                cout << ' ';
            }
            cout << values[index];
        }
        cout << '\n';
        return 0;
    } catch (const exception& error) {
        cerr << error.what() << '\n'
                  << "Usage: " << argv[0]
                  << " --threads N [--inspect | --benchmark SIZE random|sorted|reverse]\n";
        return 1;
    }
}
