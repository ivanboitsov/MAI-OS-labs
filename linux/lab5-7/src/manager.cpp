#include "messaging.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <optional>
#include <set>
#include <spawn.h>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace std;

extern char** environ;

static volatile sig_atomic_t stopping = 0;

static void stop_manager(int)
{
    stopping = 1;
}

class SessionDirectory {
    string path_;

public:
    SessionDirectory()
    {
        char pattern[] = "/tmp/mai-lab57-XXXXXX";
        if (!mkdtemp(pattern)) {
            throw runtime_error(string("mkdtemp: ") + strerror(errno));
        }
        path_ = pattern;
    }

    ~SessionDirectory()
    {
        error_code error;
        filesystem::remove_all(path_, error);
        if (error) {
            cerr << "Could not remove " << path_ << ": " << error.message() << '\n';
        }
    }

    const string& path() const { return path_; }
};

struct Node {
    int id;
    Node* parent;
    unique_ptr<Node> left;
    unique_ptr<Node> right;
    size_t size = 1;
};

static size_t subtree_size(const unique_ptr<Node>& node)
{
    return node ? node->size : 0;
}

static vector<int> route_to(const Node* node)
{
    vector<int> route;
    for (; node; node = node->parent) {
        route.push_back(node->id);
    }
    reverse(route.begin(), route.end());
    return route;
}

static bool read_integer(istringstream& input, int& value)
{
    string token;
    if (!(input >> token)) {
        return false;
    }
    const char* first = token.data();
    const char* end = first + token.size();
    if (*first == '+') {
        ++first;
        if (first == end || *first < '0' || *first > '9') {
            return false;
        }
    }
    const auto result = from_chars(first, end, value);
    return result.ec == errc{} && result.ptr == end;
}

class Manager {
    using Clock = chrono::steady_clock;
    using Reply = optional<string>;
    using Callback = function<void(Reply)>;

    struct Request {
        Clock::time_point deadline;
        Callback complete;
    };

    SessionDirectory directory_;
    Messaging messaging_{directory_.path(), "manager"};
    string worker_;
    set<pid_t> processes_;
    unique_ptr<Node> root_;
    map<int, Node*> nodes_;
    map<uint64_t, Request> requests_;
    uint64_t sequence_ = 0;

    void reap()
    {
        int status;
        for (;;) {
            const pid_t child = waitpid(-1, &status, WNOHANG);
            if (child > 0) {
                processes_.erase(child);
            } else if (child != -1 || errno != EINTR) {
                return;
            }
        }
    }

    void complete(map<uint64_t, Request>::iterator position, Reply result)
    {
        auto callback = move(position->second.complete);
        requests_.erase(position);
        callback(move(result));
    }

    bool pump(bool watch_input, long timeout)
    {
        if (stopping) {
            throw runtime_error("Interrupted");
        }
        zmq_pollitem_t items[] = {
            {messaging_.inbox(), 0, ZMQ_POLLIN, 0},
            {nullptr, STDIN_FILENO, ZMQ_POLLIN, 0}
        };
        if (zmq_poll(items, watch_input ? 2 : 1, timeout) == -1 && zmq_errno() != EINTR) {
            throw messaging_error("zmq_poll");
        }
        if (items[0].revents & ZMQ_POLLIN) {
            istringstream input(messaging_.receive());
            char type;
            uint64_t sequence;
            string result;
            if ((input >> type >> sequence >> result) && type == 'R') {
                const auto position = requests_.find(sequence);
                if (position != requests_.end()) {
                    complete(position, move(result));
                }
            }
        }
        const auto now = Clock::now();
        while (!requests_.empty() && requests_.begin()->second.deadline <= now) {
            complete(requests_.begin(), nullopt);
        }
        reap();
        return items[1].revents & (ZMQ_POLLIN | ZMQ_POLLERR);
    }

    void request(const vector<int>& route, const string& command, Callback callback)
    {
        const auto sequence = ++sequence_;
        ostringstream message;
        message << "Q " << route.size() - 1;
        for (size_t index = 1; index < route.size(); ++index) {
            message << ' ' << route[index];
        }
        message << ' ' << sequence << ' ' << command;
        if (messaging_.send(node_address(route.front()), message.str())) {
            requests_.emplace(sequence, Request{Clock::now() + chrono::seconds(1),
                                                move(callback)});
        } else {
            callback(nullopt);
        }
    }

    bool ping(const vector<int>& route)
    {
        bool finished = false;
        bool available = false;
        request(route, "P", [&](Reply reply) {
            available = reply == "pong";
            finished = true;
        });
        while (!finished) {
            pump(false, 25);
        }
        return available;
    }

    void create(int id)
    {
        if (nodes_.count(id)) {
            cout << "Error: Already exists\n";
            return;
        }
        Node* parent = nullptr;
        auto* slot = &root_;
        while (*slot) {
            parent = slot->get();
            slot = subtree_size(parent->left) <= subtree_size(parent->right)
                ? &parent->left : &parent->right;
        }
        auto route = route_to(parent);
        if (parent && !ping(route)) {
            cout << "Error: Parent is unavailable\n";
            return;
        }
        const auto address = node_address(id);
        const auto parent_address = parent ? node_address(parent->id) : "manager";
        const char* args[] = {worker_.c_str(), directory_.path().c_str(), address.c_str(),
                              parent_address.c_str(), nullptr};
        pid_t pid;
        const int error = posix_spawn(&pid, worker_.c_str(), nullptr, nullptr,
                                      const_cast<char* const*>(args), environ);
        if (error != 0) {
            cout << "Error: " << strerror(error) << '\n';
            return;
        }
        processes_.insert(pid);
        route.push_back(id);
        if (!ping(route)) {
            if (processes_.count(pid)) {
                kill(pid, SIGTERM);
            }
            cout << "Error: Worker failed to start or is unavailable\n";
            return;
        }
        *slot = make_unique<Node>(Node{id, parent, nullptr, nullptr, 1});
        nodes_.emplace(id, slot->get());
        for (auto* ancestor = parent; ancestor; ancestor = ancestor->parent) {
            ++ancestor->size;
        }
        cout << "Ok: " << pid << '\n';
    }

    void execute(int id, istringstream& arguments)
    {
        const auto node = nodes_.find(id);
        if (node == nodes_.end()) {
            cout << "Error:" << id << ": Not found\n";
            return;
        }
        int count;
        if (!read_integer(arguments, count) || count < 1 || count > 108) {
            cout << "Error:" << id << ": Expected n from 1 to 108\n";
            return;
        }
        ostringstream command;
        command << "S " << count;
        int parsed = 0;
        for (int value; parsed < count && read_integer(arguments, value); ++parsed) {
            command << ' ' << value;
        }
        string extra;
        if (parsed != count || arguments >> extra) {
            cout << "Error:" << id << ": Expected exactly n integers\n";
            return;
        }
        request(route_to(node->second), command.str(), [id](Reply reply) {
            if (!reply) {
                cout << "Error:" << id << ": Node is unavailable\n";
            } else if (*reply == "error") {
                cout << "Error:" << id << ": Worker rejected the request\n";
            } else {
                cout << "Ok:" << id << ": " << *reply << '\n';
            }
        });
    }

    void ping_all()
    {
        size_t waiting = nodes_.size();
        set<int> unavailable;
        for (const auto& [id, node] : nodes_) {
            request(route_to(node), "P", [&, id](Reply reply) {
                if (reply != "pong") {
                    unavailable.insert(id);
                }
                --waiting;
            });
        }
        while (waiting > 0) {
            pump(false, 25);
        }
        cout << "Ok: ";
        if (unavailable.empty()) {
            cout << -1;
        } else {
            for (const int id : unavailable) {
                if (id != *unavailable.begin()) {
                    cout << ';';
                }
                cout << id;
            }
        }
        cout << '\n';
    }

    bool command(const string& line)
    {
        istringstream input(line);
        string verb, extra;
        int id;
        if (!(input >> verb)) {
            return true;
        }
        if (verb == "create" && read_integer(input, id)) {
            input >> ws;
            int ignored_parent;
            if (input.eof() || (read_integer(input, ignored_parent) && !(input >> extra))) {
                create(id);
                return true;
            }
        } else if (verb == "exec" && read_integer(input, id)) {
            execute(id, input);
            return true;
        } else if (verb == "pingall" && !(input >> extra)) {
            ping_all();
            return true;
        } else if (verb == "quit" && !(input >> extra)) {
            return false;
        }
        cout << "Error: Invalid command\n";
        return true;
    }

public:
    explicit Manager(string worker) : worker_(move(worker)) {}

    ~Manager()
    {
        for (const pid_t pid : processes_) {
            // Workers have no persistent state. This also stops suspended workers.
            kill(pid, SIGKILL);
        }
        for (const pid_t pid : processes_) {
            while (waitpid(pid, nullptr, 0) == -1 && errno == EINTR) {
            }
        }
    }

    void run()
    {
        string buffer;
        bool reading = true;
        while (reading) {
            if (!pump(true, 25)) {
                continue;
            }
            char chunk[4096];
            const auto bytes = read(STDIN_FILENO, chunk, sizeof(chunk));
            if (bytes == -1) {
                if (errno == EINTR) {
                    continue;
                }
                throw runtime_error(string("read: ") + strerror(errno));
            }
            if (bytes == 0) {
                command(buffer);
                break;
            }
            buffer.append(chunk, static_cast<size_t>(bytes));
            size_t start = 0;
            for (auto end = buffer.find('\n', start); end != string::npos;
                 end = buffer.find('\n', start)) {
                if (!command(buffer.substr(start, end - start))) {
                    reading = false;
                    break;
                }
                start = end + 1;
                pump(false, 0);
            }
            buffer.erase(0, start);
        }
        while (!requests_.empty()) {
            pump(false, 25);
        }
    }
};

int main()
{
    cout << unitbuf;
    try {
        struct sigaction action {};
        action.sa_handler = stop_manager;
        sigemptyset(&action.sa_mask);
        if (sigaction(SIGINT, &action, nullptr) == -1 ||
            sigaction(SIGTERM, &action, nullptr) == -1) {
            throw runtime_error(string("sigaction: ") + strerror(errno));
        }
        const auto worker = filesystem::read_symlink("/proc/self/exe").parent_path() / "worker";
        Manager manager(worker.string());
        manager.run();
        return 0;
    } catch (const exception& error) {
        if (!stopping) {
            cerr << error.what() << '\n';
        }
        return stopping ? 130 : 1;
    }
}
