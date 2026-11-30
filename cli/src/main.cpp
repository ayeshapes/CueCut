// The `cuecut` executable: forwards argv to cuecut::cli::run_cli. No logic of its own.
#include <iostream>
#include <string>
#include <vector>

#include "cuecut/cli/cli.hpp"

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    return cuecut::cli::run_cli(args, std::cout, std::cerr);
}
