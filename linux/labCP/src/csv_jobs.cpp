#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std;

namespace fs = filesystem;
using Row = vector<string>;

static bool read_row(istream& input, Row& row)
{
    enum class State { start, plain, quoted, closed };
    State state = State::start;
    row.assign(1, {});
    bool read = false;
    for (int ch; (ch = input.get()) != char_traits<char>::eof();) {
        read = true;
        if (state == State::quoted) {
            if (ch == '"') {
                state = State::closed;
            } else {
                row.back() += static_cast<char>(ch);
            }
        } else if (ch == ',') {
            row.emplace_back();
            state = State::start;
        } else if (ch == '\r' || ch == '\n') {
            if (ch == '\r' && input.peek() == '\n') {
                input.get();
            }
            return true;
        } else if (ch == '"' && (state == State::start || state == State::closed)) {
            if (state == State::closed) {
                row.back() += '"';
            }
            state = State::quoted;
        } else if (ch == '"' || state == State::closed) {
            throw runtime_error("Invalid CSV quoting");
        } else {
            row.back() += static_cast<char>(ch);
            state = State::plain;
        }
    }
    if (input.bad() || !input.eof()) {
        throw runtime_error("Could not read CSV");
    }
    if (state == State::quoted) {
        throw runtime_error("Unclosed quoted CSV field");
    }
    return read;
}

static void write_row(ostream& output, const Row& row)
{
    for (size_t index = 0; index < row.size(); ++index) {
        if (index != 0) {
            output << ',';
        }
        const auto& field = row[index];
        if (field.find_first_of(",\"\r\n") == string::npos) {
            output << field;
        } else {
            output << '"';
            for (const char ch : field) {
                if (ch == '"') {
                    output << '"';
                }
                output << ch;
            }
            output << '"';
        }
    }
    output << '\n';
}

static ifstream open_input(const fs::path& path)
{
    ifstream input(path);
    if (!input) {
        throw runtime_error("Could not open " + path.string());
    }
    return input;
}

static void close_output(ofstream& output, const fs::path& path)
{
    output.close();
    if (!output) {
        throw runtime_error("Could not write " + path.string());
    }
}

static Row read_header(istream& input)
{
    Row header;
    if (!read_row(input, header)) {
        throw runtime_error("Missing CSV header");
    }
    return header;
}

static void check_width(const Row& header, const Row& row)
{
    if (row.size() != header.size()) {
        throw runtime_error("CSV row width differs from header");
    }
}

static void split(const fs::path& source, const fs::path& target, size_t parts)
{
    auto input = open_input(source);
    const auto header = read_header(input);
    vector<Row> rows;
    for (Row row; read_row(input, row);) {
        check_width(header, row);
        rows.push_back(move(row));
    }
    fs::create_directories(target);
    const auto chunk_size = rows.size() / parts + (rows.size() % parts != 0);
    size_t position = 0;
    for (size_t index = 0; index < parts; ++index) {
        const auto path = target / ("part_" + to_string(index) + ".csv");
        ofstream output(path);
        write_row(output, header);
        const auto count = min(chunk_size, rows.size() - position);
        for (size_t offset = 0; offset < count; ++offset) {
            write_row(output, rows[position++]);
        }
        close_output(output, path);
    }
}

struct Group {
    long double sum = 0;
    uint64_t count = 0;
};

struct Stats {
    Group male;
    Group female;
};

static size_t column(const Row& header, const string& name)
{
    const auto position = find(header.begin(), header.end(), name);
    if (position == header.end() || find(position + 1, header.end(), name) != header.end()) {
        throw runtime_error("Expected exactly one CSV column named " + name);
    }
    return static_cast<size_t>(position - header.begin());
}

static Stats analyze(const fs::path& path)
{
    auto input = open_input(path);
    const auto header = read_header(input);
    const auto gender = column(header, "gender");
    const auto amount = column(header, "transaction_amount");
    Stats stats;
    for (Row row; read_row(input, row);) {
        check_width(header, row);
        if (row[amount].empty() || (row[gender] != "Male" && row[gender] != "Female")) {
            continue;
        }
        size_t end;
        const auto value = stold(row[amount], &end);
        if (end != row[amount].size() || !isfinite(value)) {
            throw runtime_error("Invalid transaction amount in " + path.string());
        }
        auto& group = row[gender] == "Male" ? stats.male : stats.female;
        group.sum += value;
        ++group.count;
    }
    return stats;
}

static void save_stats(const fs::path& path, const Stats& stats)
{
    ofstream output(path);
    output << setprecision(numeric_limits<long double>::max_digits10)
           << stats.male.sum << ' ' << stats.male.count << '\n'
           << stats.female.sum << ' ' << stats.female.count << '\n';
    close_output(output, path);
}

static Stats combine(int count, char* paths[])
{
    Stats total;
    for (int index = 0; index < count; ++index) {
        auto input = open_input(paths[index]);
        Stats stats;
        string extra;
        if (!(input >> stats.male.sum >> stats.male.count >> stats.female.sum >> stats.female.count)
            || input >> extra) {
            throw runtime_error(string("Invalid statistics file: ") + paths[index]);
        }
        total.male.sum += stats.male.sum;
        total.male.count += stats.male.count;
        total.female.sum += stats.female.sum;
        total.female.count += stats.female.count;
    }
    return total;
}

static void print_group(const char* label, const Group& group)
{
    cout << label << " count=" << group.count << " average="
              << fixed << setprecision(2)
              << (group.count == 0 ? 0 : group.sum / group.count) << '\n';
}

int main(int argc, char* argv[])
{
    try {
        const string command = argc >= 2 ? argv[1] : "";
        if (command == "split" && argc == 5) {
            size_t parts;
            const string count = argv[4];
            const auto end = count.data() + count.size();
            const auto result = from_chars(count.data(), end, parts);
            if (result.ec != errc{} || result.ptr != end || parts == 0) {
                throw invalid_argument("parts must be a positive integer");
            }
            split(argv[2], argv[3], parts);
        } else if (command == "analyze" && argc == 4) {
            save_stats(argv[3], analyze(argv[2]));
        } else if (command == "combine" && argc >= 4) {
            save_stats(argv[2], combine(argc - 3, argv + 3));
        } else if (command == "report" && argc >= 3) {
            const auto stats = combine(argc - 2, argv + 2);
            print_group("Male", stats.male);
            print_group("Female", stats.female);
        } else {
            throw invalid_argument("Usage: csv_jobs split SOURCE DIRECTORY PARTS | "
                                        "analyze INPUT OUTPUT | combine OUTPUT INPUT... | report INPUT...");
        }
        return 0;
    } catch (const exception& error) {
        cerr << "csv_jobs: " << error.what() << '\n';
        return 1;
    }
}
