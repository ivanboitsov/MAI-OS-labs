#include "dag.h"

#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

#include <nlohmann/json.hpp>

using namespace std;

using Json = nlohmann::json;

static vector<string> strings(const Json& value, const string& context)
{
    if (!value.is_array()) {
        throw runtime_error(context + " must be an array of strings");
    }
    vector<string> result;
    for (const auto& item : value) {
        if (!item.is_string()) {
            throw runtime_error(context + " must contain only strings");
        }
        auto text = item.get<string>();
        if (text.find('\0') != string::npos) {
            throw runtime_error(context + " must not contain NUL");
        }
        result.push_back(move(text));
    }
    return result;
}

static void validate_graph(const vector<Job>& jobs)
{
    vector<size_t> degrees;
    vector<size_t> ready;
    size_t sinks = 0;
    for (size_t index = 0; index < jobs.size(); ++index) {
        degrees.push_back(jobs[index].dependencies.size());
        if (degrees.back() == 0) {
            ready.push_back(index);
        }
        sinks += jobs[index].successors.empty();
    }
    const auto sources = ready.size();
    for (size_t index = 0; index < ready.size(); ++index) {
        for (const auto next : jobs[ready[index]].successors) {
            if (--degrees[next] == 0) {
                ready.push_back(next);
            }
        }
    }
    if (ready.size() != jobs.size()) {
        throw runtime_error("The graph contains a cycle");
    }
    if (sources == 0 || sinks == 0) {
        throw runtime_error("The graph must have a start and a finish");
    }

    vector<bool> visited(jobs.size(), false);
    vector<size_t> connected{0};
    visited[0] = true;
    auto visit = [&](const vector<size_t>& neighbors) {
        for (const auto index : neighbors) {
            if (!visited[index]) {
                visited[index] = true;
                connected.push_back(index);
            }
        }
    };
    for (size_t index = 0; index < connected.size(); ++index) {
        const auto& job = jobs[connected[index]];
        visit(job.dependencies);
        visit(job.successors);
    }
    if (connected.size() != jobs.size()) {
        throw runtime_error("The graph must have one weakly connected component");
    }
}

vector<Job> load_dag(const filesystem::path& path)
{
    ifstream input(path);
    if (!input) {
        throw runtime_error("Could not open " + path.string());
    }
    vector<set<string>> keys;
    const auto config = Json::parse(input, [&](int, Json::parse_event_t event, Json& value) {
        if (event == Json::parse_event_t::object_start) {
            keys.emplace_back();
        } else if (event == Json::parse_event_t::key) {
            const auto& key = value.get_ref<const string&>();
            if (!keys.back().insert(key).second) {
                throw runtime_error("Duplicate JSON key: " + key);
            }
        } else if (event == Json::parse_event_t::object_end) {
            keys.pop_back();
        }
        return true;
    });
    const auto& definitions = config.at("jobs");
    if (!definitions.is_object() || definitions.empty()) {
        throw runtime_error("jobs must be a nonempty object");
    }
    const auto empty = Json::array();
    set<string> mutexes;
    for (const auto& name : strings(config.value("mutexes", empty), "mutexes")) {
        if (name.empty() || !mutexes.insert(name).second) {
            throw runtime_error("Mutex names must be nonempty and unique");
        }
    }

    vector<Job> jobs;
    map<string, size_t> indices;
    for (const auto& [id, definition] : definitions.items()) {
        if (id.empty() || !definition.is_object()) {
            throw runtime_error("Each job must be an object with a nonempty ID");
        }
        auto command = strings(definition.at("command"), id + ".command");
        if (command.empty() || command.front().empty()) {
            throw runtime_error(id + ": command must contain an executable");
        }
        auto mutex = definition.value("mutex", string{});
        if (definition.contains("mutex") && !mutexes.count(mutex)) {
            throw runtime_error(id + ": unknown mutex " + mutex);
        }
        indices.emplace(id, jobs.size());
        jobs.push_back({id, move(command), move(mutex), {}, {}});
    }

    for (size_t index = 0; index < jobs.size(); ++index) {
        auto& job = jobs[index];
        set<size_t> distinct;
        for (const auto& requirement : strings(definitions.at(job.id).value("depends_on", empty),
                                               job.id + ".depends_on")) {
            const auto parent = indices.find(requirement);
            if (parent == indices.end()) {
                throw runtime_error(job.id + ": unknown dependency " + requirement);
            }
            if (!distinct.insert(parent->second).second) {
                throw runtime_error(job.id + ": duplicate dependency " + requirement);
            }
            job.dependencies.push_back(parent->second);
            jobs[parent->second].successors.push_back(index);
        }
    }
    validate_graph(jobs);
    return jobs;
}
