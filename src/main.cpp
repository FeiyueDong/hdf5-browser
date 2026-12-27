#include "app/app.hpp"
#include "platform/path.hpp"

#include <iostream>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    std::vector<std::string> args;
    std::string arg_error;
    if (!h5b::platform::command_line_arguments_utf8(argc, argv, args, arg_error)) {
        std::cerr << "无法解析命令行参数：" << arg_error << '\n';
        return 1;
    }
    std::vector<std::string> files;
    if (!args.empty()) {
        for (size_t i = 1; i < args.size(); ++i) {
            if (!args[i].empty()) files.push_back(args[i]);
        }
    }
    h5b::app::App app;
    if (!app.init(files)) return 1;
    return app.run();
}
