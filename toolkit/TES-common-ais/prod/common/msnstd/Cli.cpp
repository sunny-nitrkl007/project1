#include "Cli.h"
#include "MachineSerialNumber.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;

struct Options {
    std::string msn;
    std::string subsystem;
    bool hasMsn = false;
    bool hasSubsystem = false;
    bool terse = false;
    bool debug = false;
};

std::string valueFor(const std::string& argument, const std::string& name, int& i,
                     int argc, char* argv[]) {
    if (argument == name) {
        if (++i >= argc) throw std::runtime_error("missing value for " + name);
        return argv[i];
    }
    return argument.substr(name.size() + 1);
}

bool matches(const std::string& argument, const std::string& name) {
    return argument == name || argument.compare(0, name.size() + 1, name + "=") == 0;
}

void printHelp() {
    std::cout << "Options: --msn <serial> [--subsys <path>] [--terse] [--debug] [--help]\n";
}

Options parseOptions(int argc, char* argv[], bool scenarioTool) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (matches(argument, "--msn")) {
            if (options.hasMsn) throw std::runtime_error("duplicate --msn");
            options.msn = valueFor(argument, "--msn", i, argc, argv);
            options.hasMsn = true;
        } else if (matches(argument, "--subsys")) {
            if (options.hasSubsystem) throw std::runtime_error("duplicate --subsys");
            options.subsystem = valueFor(argument, "--subsys", i, argc, argv);
            options.hasSubsystem = true;
        } else if (argument == "--terse") {
            options.terse = true;
        } else if (argument == "--debug") {
            options.debug = true;
        } else {
            throw std::runtime_error("unknown option: " + argument);
        }
    }
    if (!options.hasMsn) throw std::runtime_error("Missing machine serial number");
    if (!options.hasSubsystem) {
        const char* catDir = std::getenv("CAT_DIR");
        if (!catDir) throw std::runtime_error("--subsys or CAT_DIR is required");
        if (scenarioTool) {
            std::cout << "Missing path to subsystem mount point\nDefault mount point to $CAT_DIR\n";
        }
        options.subsystem = catDir;
    }
    return options;
}

fs::path findTable(const fs::path& subsystem) {
    const auto config = subsystem / "config";
    std::vector<fs::path> tables;
    for (const auto& entry : fs::directory_iterator(config)) {
        const auto name = entry.path().filename().string();
        const auto extension = entry.path().extension();
        if (name.compare(0, 16, "ApplicationTable") == 0 &&
            (extension == ".yaml" || extension == ".yml")) {
            tables.push_back(entry.path());
        }
    }
    if (tables.size() != 1) {
        throw std::runtime_error("expected exactly one ApplicationTable*.yaml or *.yml in " + config.string());
    }
    return tables.front();
}

std::string readVariant(const std::string& filename) {
    const char* etc = std::getenv("APP_ETC_DIR");
    fs::path directory;
    if (etc) {
        directory = etc;
    } else {
        const char* home = std::getenv("HOME");
        if (!home) throw std::runtime_error("APP_ETC_DIR and HOME are not set");
        directory = fs::path(home) / "etc";
    }
    const auto path = directory / filename;
    std::ifstream input(path);
    if (!input) {
        std::cerr << "Unable to open variant file " << path << '\n';
        return "";
    }
    std::string value((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (input.bad()) throw std::runtime_error("failed reading variant file " + path.string());
    const auto nonSpace = [](unsigned char c) { return !std::isspace(c); };
    const auto start = std::find_if(value.begin(), value.end(), nonSpace);
    const auto end = std::find_if(value.rbegin(), value.rend(), nonSpace).base();
    return start < end ? std::string(start, end) : std::string();
}
} // namespace

int runMsnCli(int argc, char* argv[], bool scenarioTool) {
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--help") {
            printHelp();
            return 255;
        }
    }

    Options options;
    try {
        options = parseOptions(argc, argv, scenarioTool);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        printHelp();
        return 255;
    }

    standalone_msn::LookupResult result;
    try {
        const auto table = standalone_msn::ApplicationTable::load(findTable(options.subsystem).string());
        const auto variant = table.needsVariant() && standalone_msn::validMsn(options.msn)
            ? readVariant(table.variantFilename()) : "";
        result = table.lookup(options.msn, variant);
    } catch (const std::exception& error) {
        std::cerr << "MSN lookup: " << error.what() << '\n';
    }
    if (result.scenario.empty()) result.scenario = "production/Unknown";

    if (options.debug) {
        std::cout << "Scenario name is: " << result.scenario << "\n\n";
        if (scenarioTool) std::cout << "Machine name is: " << result.machineName << "\n\n";
    }
    if (scenarioTool) {
        if (options.terse) std::cout << result.scenario;
        else std::cout << "Scenario name is: " << result.scenario << "\n\n";
    } else {
        if (options.terse) std::cout << result.machineName;
        else std::cout << "Machine name is: " << result.machineName << "\n\n";
    }
    return 0;
}
