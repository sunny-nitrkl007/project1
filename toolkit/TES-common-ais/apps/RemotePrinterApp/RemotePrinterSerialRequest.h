#ifndef REMOTEPRINTERSERIALREQUEST_H
#define REMOTEPRINTERSERIALREQUEST_H

#include <cstdint>
#include <string>

namespace remoteprinter_data {

enum class SerialPrinterRequestCommand : uint8_t {
    PRINT,
    TEST
};

// App-local copy of the print request (AIS: SerialPrinterRequestInterface, interfaces/SerialPrinter).
struct SerialPrinterRequest {
    static constexpr uint8_t MAX_COPIES = 3;

    SerialPrinterRequestCommand command{SerialPrinterRequestCommand::PRINT};
    std::string arg1;
    uint8_t arg2{0};

    const std::string& filePath() const { return arg1; }
    void filePath(const std::string& name) { arg1 = name; }

    uint8_t numberOfCopies() const { return (arg2 >= MAX_COPIES) ? MAX_COPIES : arg2; }
    void numberOfCopies(uint8_t copies) { arg2 = copies; }
};

}  // namespace remoteprinter_data

#endif  // REMOTEPRINTERSERIALREQUEST_H
