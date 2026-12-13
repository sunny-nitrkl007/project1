///////////////////////////////////////////////////////////////////////////////
/// @file    ConfigFileWriter.cpp
/// @brief   See ConfigFileWriter.h.
///
/// @attention COPYRIGHT (C) 2026 CATERPILLAR INC. ALL RIGHTS RESERVED.
///////////////////////////////////////////////////////////////////////////////
#include "ConfigFileWriter.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

namespace mach_serial_num
{

namespace
{

constexpr const char* WhitespaceChars = " \t\n\r\f\v";

std::string errnoText(const std::string& what, const std::filesystem::path& path)
{
    return what + " " + path.string() + ": " + std::strerror(errno);
}

} // namespace

std::string trim(const std::string& text)
{
    const auto first = text.find_first_not_of(WhitespaceChars);
    if (first == std::string::npos) {
        return std::string();
    }
    const auto last = text.find_last_not_of(WhitespaceChars);
    return text.substr(first, last - first + 1);
}

bool isValidMsn(const std::string& msn)
{
    if (msn.size() < MsnLength) {
        return false;
    }
    for (std::size_t i = 0; i < MsnLength; ++i) {
        const auto c = static_cast<unsigned char>(msn[i]);
        if (c < 0x21 || c > 0x7E) {
            return false;
        }
    }
    return true;
}

std::string truncateMsn(const std::string& msn)
{
    return msn.substr(0, MsnLength);
}

std::filesystem::path resolveEtcDirectory(const std::string& configured)
{
    if (!configured.empty()) {
        return std::filesystem::path(configured);
    }
    const char* appEtcDir = std::getenv("APP_ETC_DIR");
    if (appEtcDir != nullptr && *appEtcDir != '\0') {
        return std::filesystem::path(appEtcDir);
    }
    const char* home = std::getenv("HOME");
    if (home != nullptr && *home != '\0') {
        return std::filesystem::path(home) / "etc";
    }
    return std::filesystem::path();
}

ConfigFileWriter::ConfigFileWriter(std::filesystem::path directory, std::string fileName) :
    directory_(std::move(directory)),
    fileName_(std::move(fileName))
{
}

std::filesystem::path ConfigFileWriter::filePath() const
{
    return directory_ / fileName_;
}

std::filesystem::path ConfigFileWriter::lockFilePath() const
{
    return directory_ / (fileName_ + ".lock");
}

const std::string& ConfigFileWriter::current() const
{
    static const std::string empty;
    return current_ ? *current_ : empty;
}

const std::string& ConfigFileWriter::lastError() const
{
    return lastError_;
}

void ConfigFileWriter::loadCurrentOnce()
{
    if (current_) {
        return;
    }
    std::ifstream in(filePath());
    std::string contents;
    if (in) {
        contents.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    current_ = trim(contents);
}

ConfigFileWriter::Result ConfigFileWriter::update(const std::string& contents)
{
    loadCurrentOnce();

    const std::string trimmed = trim(contents);
    if (trimmed == *current_) {
        return Result::Unchanged;
    }

    std::error_code ec;
    if (std::filesystem::is_regular_file(lockFilePath(), ec)) {
        current_ = trimmed;
        return Result::Locked;
    }

    if (!writeAtomically(trimmed)) {
        return Result::WriteFailed;
    }

    current_ = trimmed;
    lastError_.clear();
    return Result::Written;
}

bool ConfigFileWriter::writeAtomically(const std::string& contents)
{
    const auto target = filePath();
    const auto temp = directory_ / (fileName_ + ".tmp");

    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        lastError_ = errnoText("cannot open", temp);
        return false;
    }

    std::size_t written = 0;
    while (written < contents.size()) {
        const ssize_t n = ::write(fd, contents.data() + written, contents.size() - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            lastError_ = errnoText("cannot write", temp);
            ::close(fd);
            ::unlink(temp.c_str());
            return false;
        }
        written += static_cast<std::size_t>(n);
    }

    if (::fsync(fd) != 0) {
        lastError_ = errnoText("cannot fsync", temp);
        ::close(fd);
        ::unlink(temp.c_str());
        return false;
    }
    if (::close(fd) != 0) {
        lastError_ = errnoText("cannot close", temp);
        ::unlink(temp.c_str());
        return false;
    }

    if (::rename(temp.c_str(), target.c_str()) != 0) {
        lastError_ = errnoText("cannot rename to", target);
        ::unlink(temp.c_str());
        return false;
    }

    // Persist the rename itself; the new contents are already durable, so a
    // failure here is not reported as a failed write.
    const int dirFd = ::open(directory_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirFd >= 0) {
        ::fsync(dirFd);
        ::close(dirFd);
    }
    return true;
}

const char* toString(ConfigFileWriter::Result result)
{
    switch (result) {
    case ConfigFileWriter::Result::Unchanged:
        return "unchanged";
    case ConfigFileWriter::Result::Written:
        return "written";
    case ConfigFileWriter::Result::Locked:
        return "locked";
    case ConfigFileWriter::Result::WriteFailed:
        return "write failed";
    }
    return "unknown";
}

} // namespace mach_serial_num
