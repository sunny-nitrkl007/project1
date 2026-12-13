#ifndef REMOTEPRINTERPAYLOAD_H
#define REMOTEPRINTERPAYLOAD_H

#include <climits>
#include <cstdint>
#include <ostream>
#include <string>

namespace remoteprinter_payload
{

// Proto3 wire encoding of Cat.Payload.PrinterReport (Payload/Payload.proto, Filetype 10425), byte-identical to
// the generated PrinterReport::SerializeToOstream(): fields in field-number order, default values (0, "") are not
// written. Replaces Payload/Payload.pb.* so the app needs no protobuf runtime (not available on A7H4).
class PrinterReport
{
public:
    void set_number_of_copies(uint32_t value) { numberOfCopies_ = value; }
    void set_raw_text(const std::string& value) { rawText_ = value; }

    bool SerializeToOstream(std::ostream* output) const
    {
        std::string bytes;
        if (numberOfCopies_ != 0) {
            bytes.push_back(static_cast<char>(kNumberOfCopiesTag));
            appendVarint(bytes, numberOfCopies_);
        }
        if (!rawText_.empty()) {
            bytes.push_back(static_cast<char>(kRawTextTag));
            appendVarint(bytes, rawText_.size());
            bytes.append(rawText_);
        }
        // protobuf refuses messages larger than INT_MAX bytes
        if (bytes.size() > static_cast<std::size_t>(INT_MAX)) {
            return false;
        }
        output->write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return output->good();
    }

private:
    static constexpr uint8_t kNumberOfCopiesTag = (1u << 3) | 0u;  // field 1, wire type 0 (varint)
    static constexpr uint8_t kRawTextTag = (2u << 3) | 2u;         // field 2, wire type 2 (length-delimited)

    static void appendVarint(std::string& out, uint64_t value)
    {
        while (value >= 0x80u) {
            out.push_back(static_cast<char>((value & 0x7Fu) | 0x80u));
            value >>= 7;
        }
        out.push_back(static_cast<char>(value));
    }

    uint32_t numberOfCopies_ = 0;
    std::string rawText_;
};

} // namespace remoteprinter_payload

#endif
