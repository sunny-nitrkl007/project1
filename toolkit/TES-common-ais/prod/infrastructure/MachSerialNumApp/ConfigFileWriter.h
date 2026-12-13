///////////////////////////////////////////////////////////////////////////////
/// @file    ConfigFileWriter.h
/// @brief   AIS-free replacement for the AIS msn library helpers used by
///          MachSerialNumTask (setMSN / setMachineVariant / setMachineOptions,
///          setFileContentsInEtc, msnValid, getEtcDirectory).
///
/// @attention COPYRIGHT (C) 2026 CATERPILLAR INC. ALL RIGHTS RESERVED.
///////////////////////////////////////////////////////////////////////////////
#ifndef MACH_SERIAL_NUM_APP_CONFIG_FILE_WRITER_H
#define MACH_SERIAL_NUM_APP_CONFIG_FILE_WRITER_H

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

namespace mach_serial_num
{

/// Length of a machine serial number: 3 character prefix + 5 character sequence.
constexpr std::size_t MsnLength = 8;

/// File names inside the etc directory, identical to the AIS ones.
constexpr const char* RobotFileName = "robot";
constexpr const char* VariantFileName = "variant";
constexpr const char* OptionsFileName = "options";

/// Removes leading and trailing whitespace.
std::string trim(const std::string& text);

/// Same rule as AIS msnValid(): at least MsnLength characters and the first
/// MsnLength characters are printable, non-space ASCII (0x21..0x7E).
bool isValidMsn(const std::string& msn);

/// Returns the first MsnLength characters (AIS setMSN only writes those).
std::string truncateMsn(const std::string& msn);

/// Etc directory resolution: the configured value if not empty, else
/// $APP_ETC_DIR, else $HOME/etc. Returns an empty path if none is available.
std::filesystem::path resolveEtcDirectory(const std::string& configured);

/// Keeps one file in the etc directory (robot, variant or options) up to date.
///
/// Behaviour matches AIS setFileContentsInEtc():
///  - contents are trimmed before comparing and writing,
///  - the previous value is read from the file on the first update() call,
///  - the file is only written when the trimmed value changes,
///  - a "<file>.lock" file blocks the write, but the value is still recorded
///    as current so the same value is not retried,
///  - a failed write keeps the old value so the next update() retries.
/// Unlike AIS, the file is replaced atomically (temp file + fsync + rename).
class ConfigFileWriter
{
public:
    enum class Result
    {
        Unchanged,
        Written,
        Locked,
        WriteFailed
    };

    ConfigFileWriter(std::filesystem::path directory, std::string fileName);

    Result update(const std::string& contents);

    std::filesystem::path filePath() const;
    std::filesystem::path lockFilePath() const;

    /// Value the writer currently considers stored (empty until first update()).
    const std::string& current() const;

    /// Error text of the last failed write, for logging.
    const std::string& lastError() const;

private:
    bool writeAtomically(const std::string& contents);
    void loadCurrentOnce();

    std::filesystem::path directory_;
    std::string fileName_;
    std::optional<std::string> current_;
    std::string lastError_;
};

const char* toString(ConfigFileWriter::Result result);

} // namespace mach_serial_num

#endif // MACH_SERIAL_NUM_APP_CONFIG_FILE_WRITER_H
