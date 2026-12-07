#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace y1 {
struct ProcessOutput {
    int32_t status = 0;
    std::string output, error;
};
ProcessOutput run_process(const std::vector<std::string> &argv, const std::string &input,
                          const std::string &directory);
} // namespace y1
