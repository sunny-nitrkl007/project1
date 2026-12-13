#ifndef STANDALONE_MSN_MACHINE_SERIAL_NUMBER_H
#define STANDALONE_MSN_MACHINE_SERIAL_NUMBER_H

#include <map>
#include <string>
#include <vector>

namespace standalone_msn {

struct LookupResult {
    std::string machineName;
    std::string scenario;
};

class ApplicationTable {
public:
    static ApplicationTable load(const std::string& path);

    LookupResult lookup(const std::string& msn, const std::string& variant = "") const;
    bool needsVariant() const;
    const std::string& variantFilename() const;

private:
    int version_ = 0;
    bool leadingPfx_ = false;
    bool ignoreProductId_ = false;
    std::string variantFilename_ = "variant";
    std::map<std::string, std::string> variants_;
    std::map<std::string, std::map<std::string, std::vector<std::string>>> sections_;
};

bool validMsn(const std::string& msn);

} // namespace standalone_msn

#endif
