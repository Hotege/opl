/**
 * @file opl.cpp
 * @brief The opl command: runs a script file.
 *
 * It is a thin host of the library: the loader compiles the script and the
 * files that it requires, and the vm runs the result. What the script prints
 * goes to the standard output, and every error goes to the standard error.
 */

#include <opl/loader.h>
#include <opl/opl.h>
#include <opl/vm.h>

#include <cstdio>
#include <cstring>
#include <exception>
#include <new>

namespace {
    constexpr int STATUS_OK = 0;
    constexpr int STATUS_FAILED = 1;    // the script cannot be run, or it failed
    constexpr int STATUS_USAGE = 2;     // the command line is wrong

    const char USAGE[] =
        "Usage: opl [options] <script>\n"
        "\n"
        "Runs an opl script and the files that it requires.\n"
        "\n"
        "Options:\n"
        "  -h, --help     Show this help and exit\n"
        "  -v, --version  Show the version and exit\n"
        "  --             End of options, for a script whose name starts with '-'\n"
        "\n"
        "Exit status: 0 on success, 1 if the script cannot be run or fails,\n"
        "2 on a wrong command line.\n";

    int usage_error(const char* message, const char* argument) {
        std::fprintf(stderr, "opl: %s '%s'\n\n%s", message, argument, USAGE);
        return STATUS_USAGE;
    }

    // Sends what is left in the buffer of stdout. False if some output was lost.
    bool flush_output() {
        return std::fflush(stdout) == 0 && !std::ferror(stdout);
    }

    // The status of a command that did nothing but write to stdout.
    int output_status() {
        if (!flush_output()) {
            std::fputs("opl: cannot write to the standard output\n", stderr);
            return STATUS_FAILED;
        }
        return STATUS_OK;
    }

    int run_script(const char* path) {
        opl::vm machine;
        opl::loader loader(machine);
        opl::code* program = loader.load_file(path);
        if (!program) {
            std::fprintf(stderr, "%s\n", loader.error_message());
            return STATUS_FAILED;
        }
        if (!machine.run(program)) {
            // First, so that the message comes after what the script printed
            // when both streams go to the same place.
            std::fflush(stdout);
            std::fprintf(stderr, "runtime error: %s\n", machine.error_message());
            return STATUS_FAILED;
        }
        return output_status();
    }
}

int main(int argc, char** argv) {
    int next = 1;
    if (next < argc && argv[next][0] == '-') {
        const char* option = argv[next];
        if (std::strcmp(option, "-h") == 0 || std::strcmp(option, "--help") == 0) {
            std::fputs(USAGE, stdout);
            return output_status();
        }
        if (std::strcmp(option, "-v") == 0 || std::strcmp(option, "--version") == 0) {
            std::printf("opl %s\n", opl::version());
            return output_status();
        }
        if (std::strcmp(option, "--") != 0) {
            return usage_error("unknown option", option);
        }
        next++;
    }
    if (next >= argc) {
        std::fputs(USAGE, stderr);
        return STATUS_USAGE;
    }
    if (next + 1 < argc) {
        // opl has no way to read them yet, so they are not dropped silently.
        return usage_error("unexpected argument", argv[next + 1]);
    }
    try {
        return run_script(argv[next]);
    } catch (const std::bad_alloc&) {
        std::fflush(stdout);
        std::fputs("opl: out of memory\n", stderr);
    } catch (const std::exception& e) {
        std::fflush(stdout);
        std::fprintf(stderr, "opl: %s\n", e.what());
    }
    return STATUS_FAILED;
}
