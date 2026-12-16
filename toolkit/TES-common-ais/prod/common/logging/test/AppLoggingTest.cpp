#include "AppLogging.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
using namespace cpm::logging;

namespace
{

class AppLoggingTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        dir_ = fs::temp_directory_path() /
               ("cpm_logging_" + std::to_string(::getpid()) + "_" +
                ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(dir_);
    }

    void TearDown() override
    {
        AppLogging::Shutdown();
        fs::remove_all(dir_);
    }

    LogConfig Config(const std::string& app, bool async) const
    {
        LogConfig cfg;
        cfg.appName = app;
        cfg.logDir = dir_.string();
        cfg.console = false;
        cfg.async = async;
        return cfg;
    }

    static void Write(const std::string& message, Severity s = Severity::Info)
    {
        AppLogging::Log(s, "app", __FILE__, __LINE__, __func__, std::chrono::system_clock::now(), message);
    }

    static std::vector<fs::path> RunFiles(const fs::path& where, const std::string& app)
    {
        const std::regex runFile(app + R"(_\d+_\d+\.log)");
        std::vector<fs::path> files;
        if (fs::exists(where)) {
            for (const auto& e : fs::directory_iterator(where)) {
                if (e.is_regular_file() && std::regex_match(e.path().filename().string(), runFile)) {
                    files.push_back(e.path());
                }
            }
        }
        std::sort(files.begin(), files.end());  // epoch has constant width in practice => age order
        return files;
    }

    std::vector<fs::path> LiveFiles(const std::string& app) const { return RunFiles(dir_, app); }
    std::vector<fs::path> ArchivedFiles(const std::string& app) const { return RunFiles(dir_ / "archive", app); }

    static std::string ReadAll(const fs::path& p)
    {
        std::ifstream in(p);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

    fs::path dir_;
};

class RotationTest : public AppLoggingTest, public ::testing::WithParamInterface<bool>
{
};

} // namespace

TEST_P(RotationTest, BoundsDiskUsageAndKeepsNewestData)
{
    LogConfig cfg = Config("TestApp", GetParam());
    cfg.maxSizeBytes = 64 * 1024;
    cfg.maxFiles = 3;
    cfg.queueSize = 1 << 16;
    ASSERT_TRUE(AppLogging::Init(cfg));

    const std::string payload(200, 'x');
    for (int i = 0; i < 20000; ++i) {  // ~4 MB, far above the (3 + 1) x 64 KB budget
        Write(payload + std::to_string(i));
    }
    AppLogging::Shutdown();

    // One live file (+ the stable symlink), maxFiles archives, nothing else.
    const auto live = LiveFiles("TestApp");
    const auto archived = ArchivedFiles("TestApp");
    ASSERT_EQ(live.size(), 1u);
    EXPECT_EQ(archived.size(), cfg.maxFiles);
    ASSERT_TRUE(fs::is_symlink(dir_ / "TestApp.log"));
    EXPECT_EQ(fs::read_symlink(dir_ / "TestApp.log"), live.front().filename());
    EXPECT_EQ(std::distance(fs::directory_iterator(dir_), fs::directory_iterator()), 3);  // live, symlink, archive/
    EXPECT_EQ(std::distance(fs::directory_iterator(dir_ / "archive"), fs::directory_iterator()),
              static_cast<std::ptrdiff_t>(cfg.maxFiles));

    std::uintmax_t total = 0;
    std::vector<long> indices;
    const std::regex indexRegex("x{200}(\\d+)");
    std::vector<fs::path> all = archived;
    all.push_back(live.front());
    for (const auto& path : all) {
        const auto size = fs::file_size(path);
        EXPECT_LE(size, cfg.maxSizeBytes);
        total += size;
        const std::string content = ReadAll(path);
        for (std::sregex_iterator it(content.begin(), content.end(), indexRegex), end; it != end; ++it) {
            indices.push_back(std::stol((*it)[1]));
        }
    }
    EXPECT_LE(total, (cfg.maxFiles + 1) * cfg.maxSizeBytes);

    // The newest messages survive, the oldest are gone, and nothing is lost in between.
    std::sort(indices.begin(), indices.end());
    ASSERT_FALSE(indices.empty());
    EXPECT_EQ(indices.back(), 19999);
    EXPECT_GT(indices.front(), 0);
    for (std::size_t i = 1; i < indices.size(); ++i) {
        ASSERT_EQ(indices[i], indices[i - 1] + 1) << "gap in retained messages";
    }
}

INSTANTIATE_TEST_SUITE_P(SyncAndAsync, RotationTest, ::testing::Values(false, true),
                         [](const ::testing::TestParamInfo<bool>& i) { return i.param ? "Async" : "Sync"; });

TEST_F(AppLoggingTest, LiveFileUsesRosStyleNameAndSymlink)
{
    ASSERT_TRUE(AppLogging::Init(Config("NameApp", true)));
    Write("x");
    AppLogging::Shutdown();

    const auto live = LiveFiles("NameApp");
    ASSERT_EQ(live.size(), 1u);
    const std::regex name("NameApp_" + std::to_string(::getpid()) + R"(_\d{19}\.log)");  // pid + epoch in ns
    EXPECT_TRUE(std::regex_match(live.front().filename().string(), name)) << live.front();
    EXPECT_EQ(ReadAll(dir_ / "NameApp.log"), ReadAll(live.front()));  // symlink resolves to live file
}

TEST_F(AppLoggingTest, LineFormatSeverityAndFlushOnShutdown)
{
    ASSERT_TRUE(AppLogging::Init(Config("FmtApp", true)));

    const auto now = std::chrono::system_clock::now();
    AppLogging::Log(Severity::Warn, "FmtApp", "/a/b/Source.cpp", 42, "fn", now, "hello");
    AppLogging::Log(Severity::Fatal, "rcl", "/a/b/Other.cpp", 7, "fn", now, "boom");
    AppLogging::Log(Severity::Debug, "FmtApp", "/a/b/Source.cpp", 43, "fn", now, "dbg");
    AppLogging::Shutdown();  // must drain the async queue

    const std::string all = ReadAll(dir_ / "FmtApp.log");
    EXPECT_TRUE(std::regex_search(
        all, std::regex(R"(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} \| warning \| Source\.cpp:42 \| hello\n)")));
    EXPECT_TRUE(std::regex_search(all, std::regex(R"(\| critical \| Other\.cpp:7 \| \[rcl\] boom\n)")));
    EXPECT_TRUE(std::regex_search(all, std::regex(R"(\| debug \| Source\.cpp:43 \| dbg\n)")));
    EXPECT_NE(all.find("=== FmtApp logging started"), std::string::npos);
}

TEST_F(AppLoggingTest, RawPatternWritesLinesVerbatim)
{
    LogConfig cfg = Config("RawApp", true);
    cfg.pattern = kRawPattern;
    ASSERT_TRUE(AppLogging::Init(cfg));
    // The bridge passes an empty logger name so nothing is prepended to the line.
    AppLogging::Log(Severity::Info, "", __FILE__, __LINE__, __func__, std::chrono::system_clock::now(),
                    "1764636000123456789 | INFO | /full/path/File.cpp:9 | already formatted");
    AppLogging::Shutdown();

    EXPECT_NE(ReadAll(dir_ / "RawApp.log").find("\n1764636000123456789 | INFO | /full/path/File.cpp:9 | already formatted\n"),
              std::string::npos);
}

TEST_F(AppLoggingTest, AppNameIsSanitisedForFileName)
{
    ASSERT_TRUE(AppLogging::Init(Config("a/b c", false)));
    Write("x");
    AppLogging::Shutdown();
    EXPECT_TRUE(fs::is_symlink(dir_ / "a_b_c.log"));
    EXPECT_EQ(LiveFiles("a_b_c").size(), 1u);
}

TEST_F(AppLoggingTest, PreviousRunsAreArchivedAndRetentionApplies)
{
    LogConfig cfg = Config("RunApp", false);
    cfg.maxFiles = 2;

    for (int run = 0; run < 5; ++run) {
        ASSERT_TRUE(AppLogging::Init(cfg));
        Write("run-marker-" + std::to_string(run));
        AppLogging::Shutdown();
    }

    // Live file holds the last run only; the two newest earlier runs are archived.
    ASSERT_EQ(LiveFiles("RunApp").size(), 1u);
    const std::string live = ReadAll(dir_ / "RunApp.log");
    EXPECT_NE(live.find("run-marker-4"), std::string::npos);
    EXPECT_EQ(live.find("run-marker-3"), std::string::npos);

    const auto archived = ArchivedFiles("RunApp");
    ASSERT_EQ(archived.size(), 2u);
    std::string archivedText;
    for (const auto& p : archived) {
        archivedText += ReadAll(p);
    }
    EXPECT_NE(archivedText.find("run-marker-3"), std::string::npos);
    EXPECT_NE(archivedText.find("run-marker-2"), std::string::npos);
    EXPECT_EQ(archivedText.find("run-marker-1"), std::string::npos);
}

TEST_F(AppLoggingTest, CrashLeftoversAreArchivedAndOtherFilesUntouched)
{
    fs::create_directories(dir_ / "archive");
    std::ofstream(dir_ / "CrashApp_99_1700000000000000000.log") << "crashed run";   // leftover live file
    std::ofstream(dir_ / "Other_5_1700000000000000001.log") << "other app live";    // other app
    std::ofstream(dir_ / "archive" / "Other_4_1700000000000000002.log") << "other app archive";
    std::ofstream(dir_ / "CrashApp_notes.txt") << "unrelated";
    std::ofstream(dir_ / "archive" / "CrashApp_2020.log") << "not a run-file name";

    LogConfig cfg = Config("CrashApp", false);
    cfg.maxFiles = 1;
    ASSERT_TRUE(AppLogging::Init(cfg));
    Write("new run");
    AppLogging::Shutdown();

    EXPECT_FALSE(fs::exists(dir_ / "CrashApp_99_1700000000000000000.log"));
    EXPECT_TRUE(fs::exists(dir_ / "archive" / "CrashApp_99_1700000000000000000.log"));
    EXPECT_TRUE(fs::exists(dir_ / "Other_5_1700000000000000001.log"));
    EXPECT_TRUE(fs::exists(dir_ / "archive" / "Other_4_1700000000000000002.log"));
    EXPECT_TRUE(fs::exists(dir_ / "CrashApp_notes.txt"));
    EXPECT_TRUE(fs::exists(dir_ / "archive" / "CrashApp_2020.log"));
}

TEST_F(AppLoggingTest, UnwritableDirectoryFallsBackToStderr)
{
    LogConfig cfg = Config("BadDirApp", true);
    cfg.logDir = "/proc/cpm_no_such_dir/log";  // cannot be created

    ::testing::internal::CaptureStderr();
    EXPECT_FALSE(AppLogging::Init(cfg));
    EXPECT_TRUE(AppLogging::IsInitialized());
    Write("still visible", Severity::Error);
    AppLogging::Shutdown();
    const std::string err = ::testing::internal::GetCapturedStderr();

    EXPECT_NE(err.find("cannot open log file"), std::string::npos);
    EXPECT_NE(err.find("still visible"), std::string::npos);
    EXPECT_FALSE(AppLogging::IsInitialized());
}

TEST_F(AppLoggingTest, ShutdownIsIdempotentAndLogAfterShutdownIsIgnored)
{
    ASSERT_TRUE(AppLogging::Init(Config("Idem", true)));
    AppLogging::Shutdown();
    AppLogging::Shutdown();
    EXPECT_FALSE(AppLogging::IsInitialized());
    Write("dropped silently");
    AppLogging::Flush();
    EXPECT_EQ(AppLogging::DroppedMessages(), 0u);
}

TEST_F(AppLoggingTest, QueueOverflowDropsOldestWithoutBlocking)
{
    LogConfig cfg = Config("Overflow", true);
    cfg.queueSize = 2;
    ASSERT_TRUE(AppLogging::Init(cfg));

    const std::string payload(512, 'o');
    std::vector<std::thread> producers;
    std::atomic<bool> stop{false};
    for (int t = 0; t < 4; ++t) {
        producers.emplace_back([&] {
            while (!stop.load()) {
                Write(payload);
            }
        });
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (AppLogging::DroppedMessages() == 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    stop = true;
    for (auto& t : producers) {
        t.join();  // returns promptly only if producers are never blocked
    }

    EXPECT_GT(AppLogging::DroppedMessages(), 0u);
}

TEST_F(AppLoggingTest, ReinitWhileOtherThreadsLog)
{
    ASSERT_TRUE(AppLogging::Init(Config("Reinit", true)));

    std::atomic<bool> stop{false};
    std::vector<std::thread> producers;
    for (int t = 0; t < 4; ++t) {
        producers.emplace_back([&] {
            while (!stop.load()) {
                Write("concurrent");
            }
        });
    }

    for (int i = 0; i < 20; ++i) {
        LogConfig cfg = Config("Reinit", (i % 2) == 0);
        cfg.maxSizeBytes = 32 * 1024;
        ASSERT_TRUE(AppLogging::Init(cfg));
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    stop = true;
    for (auto& t : producers) {
        t.join();
    }

    Write("final");
    AppLogging::Shutdown();
    EXPECT_NE(ReadAll(dir_ / "Reinit.log").find("final"), std::string::npos);
}
