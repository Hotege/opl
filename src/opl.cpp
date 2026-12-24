/**
 * @file opl.cpp
 * @brief The opl command: runs a script, or compiles it to a bytecode file.
 *
 * It is a thin host of the library: the loader compiles the script and the
 * files that it requires, the serializer writes and reads bytecode files, and
 * the vm runs the result. What the script prints
 * goes to the standard output, and every error goes to the standard error.
 */

#include <opl/loader.h>
#include <opl/opl.h>
#include <opl/serializer.h>
#include <opl/vm.h>

#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <new>
#include <string>

namespace {
    constexpr int STATUS_OK = 0;
    constexpr int STATUS_FAILED = 1;    // the script cannot be run, or it failed
    constexpr int STATUS_USAGE = 2;     // the command line is wrong

    const char USAGE[] =
        "Usage: opl [options] <file>\n"
        "       opl -c [-o <out>] [--strip] <script>\n"
        "\n"
        "Runs an opl script and the files that it requires, or a bytecode file.\n"
        "With -c, compiles them into one bytecode file instead. Only run bytecode\n"
        "files from sources that you trust.\n"
        "\n"
        "Options:\n"
        "  -c, --compile  Write a bytecode file and do not run the script\n"
        "  -o <out>       The file to write, with -c. Default: <script> with the\n"
        "                 extension .oplc\n"
        "  --strip        Leave the line numbers out, with -c\n"
        "  -h, --help     Show this help and exit\n"
        "  -v, --version  Show the version and exit\n"
        "  --             End of options, for a script whose name starts with '-'\n"
        "\n"
        "Exit status: 0 on success, 1 if the script cannot be compiled or run, or fails,\n"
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

    int run_file(const char* path) {
        opl::vm machine;
        opl::loader loader(machine);
        opl::serializer serializer(machine);
        // Told apart by the content: no source file starts like a bytecode file.
        opl::code* program = nullptr;
        if (opl::serializer::is_bytecode_file(path)) {
            program = serializer.load_file(path);
            if (!program) {
                std::fprintf(stderr, "%s\n", serializer.error_message());
                return STATUS_FAILED;
            }
        } else {
            program = loader.load_file(path);
            if (!program) {
                std::fprintf(stderr, "%s\n", loader.error_message());
                return STATUS_FAILED;
            }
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

    int compile_file(const char* path, const char* output, bool strip) {
        namespace fs = std::filesystem;
        if (opl::serializer::is_bytecode_file(path)) {
            std::fprintf(stderr, "opl: '%s' is already a bytecode file\n", path);
            return STATUS_FAILED;
        }
        const std::string target = output ? std::string(output)
            : fs::path(path).replace_extension(".oplc").string();
        opl::vm machine;
        opl::loader loader(machine);
        opl::code* program = loader.load_file(path);
        if (!program) {
            std::fprintf(stderr, "%s\n", loader.error_message());
            return STATUS_FAILED;
        }
        // Only a bytecode file is ever replaced, so that a slip in the command
        // line cannot destroy a source file.
        std::error_code ec;
        if (fs::exists(target, ec) && !opl::serializer::is_bytecode_file(target.c_str())) {
            std::fprintf(stderr, "opl: will not overwrite '%s', which is not a bytecode file\n", target.c_str());
            return STATUS_FAILED;
        }
        opl::serializer serializer(machine);
        if (!serializer.save_file(program, target.c_str(), strip)) {
            std::fprintf(stderr, "%s\n", serializer.error_message());
            return STATUS_FAILED;
        }
        return STATUS_OK;
    }
}

int main(int argc, char** argv) {
    bool compile = false;
    bool strip = false;
    const char* output = nullptr;
    int next = 1;
    // The options come before the file.
    while (next < argc && argv[next][0] == '-') {
        const char* option = argv[next++];
        if (std::strcmp(option, "--") == 0) {
            break;
        }
        if (std::strcmp(option, "-h") == 0 || std::strcmp(option, "--help") == 0) {
            std::fputs(USAGE, stdout);
            return output_status();
        }
        if (std::strcmp(option, "-v") == 0 || std::strcmp(option, "--version") == 0) {
            std::printf("opl %s\n", opl::version());
            return output_status();
        }
        if (std::strcmp(option, "-c") == 0 || std::strcmp(option, "--compile") == 0) {
            compile = true;
        } else if (std::strcmp(option, "--strip") == 0) {
            strip = true;
        } else if (std::strcmp(option, "-o") == 0) {
            if (next >= argc) {
                return usage_error("missing file after", option);
            }
            if (output) {
                return usage_error("repeated option", option);
            }
            output = argv[next++];
        } else {
            return usage_error("unknown option", option);
        }
    }
    if (!compile && (output || strip)) {
        return usage_error("missing -c for", output ? "-o" : "--strip");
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
        return compile ? compile_file(argv[next], output, strip) : run_file(argv[next]);
    } catch (const std::bad_alloc&) {
        std::fflush(stdout);
        std::fputs("opl: out of memory\n", stderr);
    } catch (const std::exception& e) {
        std::fflush(stdout);
        std::fprintf(stderr, "opl: %s\n", e.what());
    }
    return STATUS_FAILED;
}
