#include "MachineSerialNumber.h"

#include <yaml.h>

#include <algorithm>
#include <cstdio>
#include <limits>
#include <memory>
#include <stdexcept>

namespace standalone_msn {
namespace {

struct FileCloser {
    void operator()(FILE* file) const { std::fclose(file); }
};
using File = std::unique_ptr<FILE, FileCloser>;

class YamlDocument {
public:
    explicit YamlDocument(const std::string& path) {
        File file(std::fopen(path.c_str(), "rb"));
        if (!file) {
            throw std::runtime_error("cannot open application table: " + path);
        }
        yaml_parser_t parser;
        if (!yaml_parser_initialize(&parser)) {
            throw std::runtime_error("cannot initialize YAML parser");
        }
        yaml_parser_set_input_file(&parser, file.get());
        if (!yaml_parser_load(&parser, &document_)) {
            const std::string error = parser.problem ? parser.problem : "invalid YAML";
            yaml_parser_delete(&parser);
            throw std::runtime_error(path + ": " + error);
        }
        yaml_document_t extra;
        if (!yaml_parser_load(&parser, &extra)) {
            const std::string error = parser.problem ? parser.problem : "invalid YAML";
            yaml_document_delete(&document_);
            yaml_parser_delete(&parser);
            throw std::runtime_error(path + ": " + error);
        }
        const bool multipleDocuments = yaml_document_get_root_node(&extra) != nullptr;
        yaml_document_delete(&extra);
        yaml_parser_delete(&parser);
        if (multipleDocuments) {
            yaml_document_delete(&document_);
            throw std::runtime_error(path + ": multiple YAML documents are not supported");
        }
    }

    ~YamlDocument() { yaml_document_delete(&document_); }
    YamlDocument(const YamlDocument&) = delete;
    YamlDocument& operator=(const YamlDocument&) = delete;

    yaml_node_t* root() { return yaml_document_get_root_node(&document_); }
    yaml_node_t* node(int id) { return yaml_document_get_node(&document_, id); }

private:
    yaml_document_t document_{};
};

std::string scalar(yaml_node_t* node, const std::string& context) {
    if (!node || node->type != YAML_SCALAR_NODE) {
        throw std::runtime_error(context + " must be a scalar");
    }
    return std::string(reinterpret_cast<const char*>(node->data.scalar.value),
                       node->data.scalar.length);
}

template <typename Callback>
void eachMapping(YamlDocument& document, yaml_node_t* node,
                 const std::string& context, Callback callback) {
    if (!node || node->type != YAML_MAPPING_NODE) {
        throw std::runtime_error(context + " must be a mapping");
    }
    std::map<std::string, bool> seen;
    for (auto pair = node->data.mapping.pairs.start; pair != node->data.mapping.pairs.top; ++pair) {
        const auto key = scalar(document.node(pair->key), context + " key");
        if (!seen.emplace(key, true).second) {
            throw std::runtime_error(context + ": duplicate key " + key);
        }
        callback(key, document.node(pair->value));
    }
}

bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

int number(const std::string& text, const std::string& context) {
    if (text.empty() || !std::all_of(text.begin(), text.end(), digit)) {
        throw std::runtime_error(context + " must contain ASCII digits");
    }
    int result = 0;
    for (char c : text) {
        const int value = c - '0';
        if (result > (std::numeric_limits<int>::max() - value) / 10) {
            throw std::runtime_error(context + " is too large");
        }
        result = result * 10 + value;
    }
    return result;
}

bool flag(yaml_node_t* node, const std::string& context) {
    const auto value = scalar(node, context);
    if (value == "0" || value == "false") return false;
    if (value == "1" || value == "true") return true;
    throw std::runtime_error(context + " must be 0, 1, false or true");
}

} // namespace

ApplicationTable ApplicationTable::load(const std::string& path) {
    YamlDocument document(path);
    ApplicationTable table;
    eachMapping(document, document.root(), "application table",
        [&](const std::string& name, yaml_node_t* value) {
            if (name == "FileInfo") {
                eachMapping(document, value, name, [&](const std::string& key, yaml_node_t* item) {
                    if (key == "version") {
                        table.version_ = number(scalar(item, key), key);
                    } else if (key == "leadingPFX") {
                        table.leadingPfx_ = flag(item, key);
                    } else if (key == "ignoreProductID") {
                        table.ignoreProductId_ = flag(item, key);
                    } else if (key == "variantFilename") {
                        table.variantFilename_ = scalar(item, key);
                    } else {
                        throw std::runtime_error("unknown FileInfo key: " + key);
                    }
                });
            } else if (name == "VariantStrings") {
                eachMapping(document, value, name, [&](const std::string& key, yaml_node_t* item) {
                    table.variants_.emplace(key, scalar(item, name + "." + key));
                });
            } else {
                auto& section = table.sections_[name];
                eachMapping(document, value, name, [&](const std::string& key, yaml_node_t* item) {
                    if (!item || item->type != YAML_SEQUENCE_NODE) {
                        throw std::runtime_error(name + "." + key + " must be a sequence");
                    }
                    std::vector<std::string> row;
                    for (auto it = item->data.sequence.items.start; it != item->data.sequence.items.top; ++it) {
                        row.push_back(scalar(document.node(*it), name + "." + key));
                    }
                    section.emplace(key, std::move(row));
                });
            }
        });
    if (table.version_ > 1) {
        throw std::runtime_error("unsupported application table version");
    }
    return table;
}

bool validMsn(const std::string& msn) {
    return msn.size() == 8 &&
           std::all_of(msn.begin(), msn.begin() + 3, [](char c) { return letter(c) || digit(c); }) &&
           std::all_of(msn.begin() + 3, msn.end(), digit);
}

LookupResult ApplicationTable::lookup(const std::string& msn, const std::string& variant) const {
    LookupResult result;
    if (!validMsn(msn)) return result;
    if (ignoreProductId_) {
        const auto it = variants_.find(variant);
        if (it != variants_.end()) result.scenario = it->second;
        return result;
    }
    const std::string prefix = msn.substr(0, 3);
    if (!leadingPfx_ && digit(prefix[0])) return result;
    const auto section = sections_.find((leadingPfx_ ? "PFX_" : "") + prefix);
    if (section == sections_.end()) return result;

    const int index = number(msn.substr(3), "MSN index");
    for (const auto& entry : section->second) {
        const auto& row = entry.second;
        const std::size_t expected = version_ == 0 ? 4 : 5;
        if (row.size() != expected) {
            throw std::runtime_error(prefix + "." + entry.first + " has an invalid number of fields");
        }
        const int min = number(row[0], entry.first + " minimum");
        const int max = number(row[1], entry.first + " maximum");
        if (index >= min && index <= max) {
            result.machineName = row[2];
            if (version_ == 0 || row[3] == "---" || row[3] == variant) {
                result.scenario = row[version_ == 0 ? 3 : 4];
                return result;
            }
        }
    }
    return result;
}

bool ApplicationTable::needsVariant() const { return version_ != 0 || ignoreProductId_; }
const std::string& ApplicationTable::variantFilename() const { return variantFilename_; }

} // namespace standalone_msn
