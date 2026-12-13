#include "MachineSerialNumber.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
int failures = 0;

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

void writeFixture(const std::string& content) {
    std::ofstream out("msn-test-fixture.yaml");
    out << content;
    if (!out) throw std::runtime_error("could not write test fixture");
}

standalone_msn::ApplicationTable fixture(const std::string& content) {
    writeFixture(content);
    return standalone_msn::ApplicationTable::load("msn-test-fixture.yaml");
}

void expectInvalid(const std::string& content) {
    try {
        fixture(content);
        check(false, "malformed table was accepted");
    } catch (const std::runtime_error&) {
    }
}
} // namespace

int main(int argc, char* argv[]) {
    if (argc != 2) return 2;
    try {
        using standalone_msn::validMsn;
        const auto loader = standalone_msn::ApplicationTable::load(argv[1]);
        const auto name = loader.lookup("CAT50700");
        check(name.machineName == "CAT_950_14A_STD" && name.scenario == "production", "loader entry");
        check(loader.lookup("CAT00000").machineName == "NOT_SET", "leading zeros");
        check(loader.lookup("CAT99999").scenario == "demo", "demo entry");
        check(loader.lookup("cat50700").machineName.empty(), "case-sensitive prefix");
        check(loader.lookup("CAT50799").machineName.empty(), "unsupported index");
        check(validMsn("5RG00001") && !validMsn("CAT5070") && !validMsn("CAT50x00"), "MSN validation");

        const auto variant = fixture(R"(
FileInfo: {version: 1, leadingPFX: 1, variantFilename: variant_pose}
PFX_5RG:
  "02": ["00001", "00010", "Second", "---", "fallback"]
  "01": ["00001", "00010", "First", "correct", "matched"]
)");
        check(variant.needsVariant() && variant.variantFilename() == "variant_pose", "variant config");
        auto result = variant.lookup("5RG00001", "correct");
        check(result.machineName == "First" && result.scenario == "matched", "sorted precedence and lower bound");
        result = variant.lookup("5RG00010", "other");
        check(result.machineName == "Second" && result.scenario == "fallback", "wildcard and upper bound");
        check(variant.lookup("5RG00011", "correct").machineName.empty(), "outside range");

        const auto mismatch = fixture(R"(
FileInfo: {version: 1}
CAT: {"01": ["00001", "00001", "LastCandidate", "required", "production"]}
)");
        result = mismatch.lookup("CAT00001", "different");
        check(result.machineName == "LastCandidate" && result.scenario.empty(), "legacy unmatched variant name");

        const auto ignore = fixture(R"(
FileInfo: {ignoreProductID: 1}
VariantStrings: {A: production/variant}
)");
        check(ignore.lookup("CAT00001", "A").scenario == "production/variant", "ignoreProductID mapping");
        check(ignore.lookup("invalid", "A").scenario.empty(), "ignoreProductID validates MSN");

        const auto numeric = fixture(R"(
CAT: {"00": ["0", "99999", "Name", "production"]}
)");
        check(numeric.lookup("1AT00001").scenario.empty(), "numeric prefix needs leadingPFX");

        expectInvalid("CAT: {}\nCAT: {}\n");
        expectInvalid("FileInfo: {version: 2}\n");
        expectInvalid("CAT: {}\n---\nCAT: {}\n");
        expectInvalid("CAT: [\n");
        const auto badRow = fixture("CAT: {\"00\": [\"x\", \"9\", \"Name\", \"production\"]}\n");
        try {
            badRow.lookup("CAT00001");
            check(false, "invalid row was accepted");
        } catch (const std::runtime_error&) {
        }
    } catch (const std::exception& error) {
        std::cerr << "Unexpected error: " << error.what() << '\n';
        ++failures;
    }
    std::remove("msn-test-fixture.yaml");
    return failures == 0 ? 0 : 1;
}
