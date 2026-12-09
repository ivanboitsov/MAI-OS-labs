#ifndef LABCP_DAG_H
#define LABCP_DAG_H

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

struct Job {
    std::string id;
    std::vector<std::string> command;
    std::string mutex;
    std::vector<std::size_t> dependencies;
    std::vector<std::size_t> successors;
};

std::vector<Job> load_dag(const std::filesystem::path& path);

#endif
