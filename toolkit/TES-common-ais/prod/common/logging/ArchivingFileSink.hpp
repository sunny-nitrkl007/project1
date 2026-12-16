#pragma once

#include <spdlog/details/file_helper.h>
#include <spdlog/details/null_mutex.h>
#include <spdlog/sinks/base_sink.h>

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace cpm::logging
{

// File sink that keeps ROS2's own file naming and adds size-based rotation with an
// archive folder:
//
//   <dir>/<base>_<pid>_<epoch_ns>.log      live file (same pattern rcl_logging_spdlog uses)
//   <dir>/<base>.log                       symlink to the live file (tail -f, collectors)
//   <dir>/archive/<base>_<pid>_<epoch_ns>.log   closed files, newest `maxArchives` kept
//
// Rotation never renames: when the live file would exceed `maxSize` it is closed and
// moved into archive/, and a new live file with a fresh epoch (same pid) is opened.
// Live files of earlier runs (left over after shutdown or a crash) are moved to archive/
// on construction. Only files of this app (`<base>_<digits>_<digits>.log`) are touched.
// Disk use is bounded by (maxArchives + 1) * maxSize (a single oversized message excepted).
// Two processes with the same <base> in one directory are not supported.
template <typename Mutex>
class ArchivingFileSink final : public spdlog::sinks::base_sink<Mutex>
{
public:
    ArchivingFileSink(std::filesystem::path dir,
                      std::string baseName,
                      std::size_t maxSizeBytes,
                      std::size_t maxArchives)
        : dir_(std::move(dir)),
          archiveDir_(dir_ / "archive"),
          base_(std::move(baseName)),
          maxSize_(maxSizeBytes == 0 ? 1 : maxSizeBytes),
          maxArchives_(maxArchives),
          pid_(static_cast<long>(::getpid()))
    {
        std::filesystem::create_directories(archiveDir_);
        ArchiveLeftovers();
        Prune();
        OpenNew();
    }

protected:
    void sink_it_(const spdlog::details::log_msg& msg) override
    {
        spdlog::memory_buf_t formatted;
        this->formatter_->format(msg, formatted);

        if (!open_) {
            OpenNew();  // a previous rotation failed to open a file; retry
        }
        // Never rotate an empty file: a single oversized message is written as is.
        if (currentSize_ > 0 && currentSize_ + formatted.size() > maxSize_) {
            Rotate();
        }
        file_.write(formatted);
        currentSize_ += formatted.size();
    }

    void flush_() override
    {
        if (open_) {
            file_.flush();
        }
    }

private:
    struct RunFile
    {
        long pid;
        std::uint64_t epoch;
        std::filesystem::path path;
    };

    static std::uint64_t NowNs()
    {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                               std::chrono::system_clock::now().time_since_epoch())
                                               .count());
    }

    static bool AllDigits(const std::string& s)
    {
        return !s.empty() && s.size() <= 19 &&
               std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
    }

    // Accepts exactly <base>_<digits>_<digits>.log
    bool ParseRunFile(const std::filesystem::path& p, RunFile& out) const
    {
        const std::string name = p.filename().string();
        const std::string prefix = base_ + "_";
        constexpr char kSuffix[] = ".log";
        if (name.size() <= prefix.size() + 4 || name.compare(0, prefix.size(), prefix) != 0 ||
            name.compare(name.size() - 4, 4, kSuffix) != 0) {
            return false;
        }
        const std::string middle = name.substr(prefix.size(), name.size() - prefix.size() - 4);
        const std::size_t sep = middle.find('_');
        if (sep == std::string::npos) {
            return false;
        }
        const std::string pid = middle.substr(0, sep);
        const std::string epoch = middle.substr(sep + 1);
        if (!AllDigits(pid) || !AllDigits(epoch)) {
            return false;
        }
        out = {std::stol(pid), std::stoull(epoch), p};
        return true;
    }

    std::vector<RunFile> CollectRunFiles(const std::filesystem::path& where, bool regularOnly) const
    {
        std::vector<RunFile> found;
        std::error_code ec;
        for (std::filesystem::directory_iterator it(where, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code statEc;
            if (regularOnly && !it->is_regular_file(statEc)) {
                continue;
            }
            RunFile f;
            if (ParseRunFile(it->path(), f)) {
                found.push_back(std::move(f));
            }
        }
        return found;
    }

    void MoveToArchive(const std::filesystem::path& from, const std::filesystem::path& archiveName)
    {
        std::error_code ec;
        std::filesystem::rename(from, archiveDir_ / archiveName, ec);
        if (ec) {
            std::filesystem::remove(from, ec);  // keep the size bound even if the move fails
        }
    }

    void ArchiveLeftovers()
    {
        // A plain <base>.log (not a symlink) cannot be re-pointed; archive it under its mtime.
        const std::filesystem::path stable = dir_ / (base_ + ".log");
        std::error_code ec;
        if (std::filesystem::is_regular_file(stable, ec) && !std::filesystem::is_symlink(stable, ec)) {
            struct stat st{};
            const auto mtimeNs = (::stat(stable.c_str(), &st) == 0)
                                     ? static_cast<std::uint64_t>(st.st_mtime) * 1000000000ull
                                     : NowNs();
            MoveToArchive(stable, base_ + "_0_" + std::to_string(mtimeNs) + ".log");
        }
        for (const RunFile& f : CollectRunFiles(dir_, true)) {
            MoveToArchive(f.path, f.path.filename());
        }
    }

    void Prune()
    {
        std::vector<RunFile> archived = CollectRunFiles(archiveDir_, false);
        std::sort(archived.begin(), archived.end(), [](const RunFile& l, const RunFile& r) {
            return l.epoch != r.epoch ? l.epoch > r.epoch : l.pid > r.pid;  // newest first
        });
        std::error_code ec;
        for (std::size_t i = maxArchives_; i < archived.size(); ++i) {
            std::filesystem::remove(archived[i].path, ec);
        }
    }

    void Rotate()
    {
        file_.close();
        open_ = false;
        MoveToArchive(livePath_, livePath_.filename());
        Prune();
        OpenNew();
    }

    void OpenNew()
    {
        lastEpoch_ = std::max(NowNs(), lastEpoch_ + 1);  // strictly increasing => name order == age
        livePath_ = dir_ / (base_ + "_" + std::to_string(pid_) + "_" + std::to_string(lastEpoch_) + ".log");
        file_.open(livePath_.string(), false);
        open_ = true;
        currentSize_ = 0;
        UpdateSymlink();
    }

    // Best effort: filesystems without symlinks simply go without the stable name.
    void UpdateSymlink()
    {
        const std::filesystem::path stable = dir_ / (base_ + ".log");
        const std::filesystem::path tmp = dir_ / (base_ + ".log.tmp");
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        std::filesystem::create_symlink(livePath_.filename(), tmp, ec);
        if (!ec) {
            std::filesystem::rename(tmp, stable, ec);
        }
    }

    std::filesystem::path dir_;
    std::filesystem::path archiveDir_;
    std::string base_;
    std::size_t maxSize_;
    std::size_t maxArchives_;
    long pid_;

    std::filesystem::path livePath_;
    spdlog::details::file_helper file_;
    bool open_ = false;
    std::size_t currentSize_ = 0;
    std::uint64_t lastEpoch_ = 0;
};

using ArchivingFileSinkMt = ArchivingFileSink<std::mutex>;
using ArchivingFileSinkSt = ArchivingFileSink<spdlog::details::null_mutex>;

} // namespace cpm::logging
