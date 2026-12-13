///////////////////////////////////////////////////////////////////////////////
/// @file    ConfigFileWriterTests.cpp
/// @brief   Host unit tests for ConfigFileWriter (no ROS, no AIS).
///////////////////////////////////////////////////////////////////////////////
#include "ConfigFileWriter.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include <unistd.h>

namespace fs = std::filesystem;
using mach_serial_num::ConfigFileWriter;

namespace
{

int failures = 0;

void check(bool condition, const std::string& what)
{
    if (!condition) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}

std::string readFile(const fs::path& path)
{
    std::ifstream in(path);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void writeFile(const fs::path& path, const std::string& contents)
{
    std::ofstream(path) << contents;
}

fs::path makeTempDir()
{
    std::string pattern = (fs::temp_directory_path() / "msnapp-test-XXXXXX").string();
    if (::mkdtemp(pattern.data()) == nullptr) {
        std::perror("mkdtemp");
        std::exit(2);
    }
    return fs::path(pattern);
}

void testMsnValidation()
{
    check(mach_serial_num::isValidMsn("CAT72700"), "CAT72700 is valid");
    check(mach_serial_num::isValidMsn("ABC-1234"), "printable non-alnum is valid, as in AIS");
    check(mach_serial_num::isValidMsn("CAT999991"), "longer than 8 characters is valid");
    check(!mach_serial_num::isValidMsn("CAT7270"), "7 characters is invalid");
    check(!mach_serial_num::isValidMsn("CAT 2700"), "space is invalid");
    check(!mach_serial_num::isValidMsn(std::string("CAT\x01" "2700")), "control character is invalid");
    check(!mach_serial_num::isValidMsn(std::string("CAT\x7f" "2700")), "DEL is invalid");
    check(mach_serial_num::truncateMsn("CAT99999XYZ") == "CAT99999", "truncate to 8 characters");
}

void testWriteOnlyOnChange(const fs::path& dir)
{
    writeFile(dir / "robot", "CAT72700\n");
    ConfigFileWriter writer(dir, "robot");

    check(writer.update("  CAT72700 \n") == ConfigFileWriter::Result::Unchanged,
          "same trimmed value as the existing file is not rewritten");

    check(writer.update("CAT99999\n") == ConfigFileWriter::Result::Written, "new value is written");
    check(readFile(dir / "robot") == "CAT99999", "file holds the trimmed value without newline");
    check(!fs::exists(dir / "robot.tmp"), "temp file is removed after rename");

    check(writer.update("CAT99999") == ConfigFileWriter::Result::Unchanged, "repeat value is ignored");
}

void testFirstValueReadLazily(const fs::path& dir)
{
    ConfigFileWriter writer(dir, "variant");
    writeFile(dir / "variant", "MWL");
    check(writer.update("MWL") == ConfigFileWriter::Result::Unchanged,
          "previous value is read on first update, not at construction");
}

void testMissingFileIsCreated(const fs::path& dir)
{
    ConfigFileWriter writer(dir, "options");
    check(writer.update("OPT1") == ConfigFileWriter::Result::Written, "missing file is created");
    check(readFile(dir / "options") == "OPT1", "created file content");
}

void testLockFile(const fs::path& dir)
{
    writeFile(dir / "robot", "CAT72700");
    writeFile(dir / "robot.lock", "");
    ConfigFileWriter writer(dir, "robot");

    check(writer.update("CAT99999") == ConfigFileWriter::Result::Locked, "lock file blocks the write");
    check(readFile(dir / "robot") == "CAT72700", "locked file is unchanged");
    check(writer.update("CAT99999") == ConfigFileWriter::Result::Unchanged,
          "locked value is recorded and not retried, as in AIS");

    fs::remove(dir / "robot.lock");
    check(writer.update("CAT63700") == ConfigFileWriter::Result::Written, "write works once unlocked");
    check(readFile(dir / "robot") == "CAT63700", "unlocked write content");
}

void testWriteFailureRetries(const fs::path& dir)
{
    const fs::path missing = dir / "does-not-exist";
    ConfigFileWriter writer(missing, "robot");
    check(writer.update("CAT72700") == ConfigFileWriter::Result::WriteFailed, "missing directory fails");
    check(!writer.lastError().empty(), "failure has an error text");

    fs::create_directory(missing);
    check(writer.update("CAT72700") == ConfigFileWriter::Result::Written,
          "failed value is retried on the next update");
}

void testEtcDirectoryResolution()
{
    ::setenv("APP_ETC_DIR", "/opt/appdata/CPM/etc", 1);
    ::setenv("HOME", "/home/test", 1);
    check(mach_serial_num::resolveEtcDirectory("/custom") == fs::path("/custom"), "parameter wins");
    check(mach_serial_num::resolveEtcDirectory("") == fs::path("/opt/appdata/CPM/etc"), "APP_ETC_DIR is next");
    ::unsetenv("APP_ETC_DIR");
    check(mach_serial_num::resolveEtcDirectory("") == fs::path("/home/test/etc"), "HOME/etc fallback");
    ::unsetenv("HOME");
    check(mach_serial_num::resolveEtcDirectory("").empty(), "nothing set gives an empty path");
}

} // namespace

int main()
{
    const fs::path root = makeTempDir();
    const auto sub = [&root](const std::string& name) {
        fs::create_directory(root / name);
        return root / name;
    };

    testMsnValidation();
    testWriteOnlyOnChange(sub("change"));
    testFirstValueReadLazily(sub("lazy"));
    testMissingFileIsCreated(sub("missing"));
    testLockFile(sub("lock"));
    testWriteFailureRetries(sub("failure"));
    testEtcDirectoryResolution();

    fs::remove_all(root);

    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "All ConfigFileWriter tests passed\n";
    return 0;
}
