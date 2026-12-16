#include "LogConfig.hpp"

#include <gtest/gtest.h>

#include <cstdlib>

using cpm::logging::LogConfig;

namespace
{

class LogConfigTest : public ::testing::Test
{
protected:
    void SetUp() override { ClearEnv(); }
    void TearDown() override { ClearEnv(); }

    static void ClearEnv()
    {
        for (const char* name : {"CPM_LOG_DIR", "CPM_LOG_MAX_SIZE_MB", "CPM_LOG_MAX_FILES",
                                 "CPM_LOG_CONSOLE", "CPM_LOG_ASYNC"}) {
            ::unsetenv(name);
        }
    }
};

} // namespace

TEST_F(LogConfigTest, Defaults)
{
    const LogConfig cfg = LogConfig::FromEnvironment("MyApp");
    EXPECT_EQ(cfg.appName, "MyApp");
    EXPECT_EQ(cfg.logDir, "/opt/appdata/CPM/log");
    EXPECT_EQ(cfg.maxSizeBytes, 5u * 1024u * 1024u);
    EXPECT_EQ(cfg.maxFiles, 4u);
    EXPECT_TRUE(cfg.console);
    EXPECT_TRUE(cfg.async);
    EXPECT_EQ(cfg.pattern, cpm::logging::kDefaultPattern);
}

TEST_F(LogConfigTest, EnvironmentOverrides)
{
    ::setenv("CPM_LOG_DIR", "/var/tmp/cpm_log", 1);
    ::setenv("CPM_LOG_MAX_SIZE_MB", "2", 1);
    ::setenv("CPM_LOG_MAX_FILES", "0", 1);
    ::setenv("CPM_LOG_CONSOLE", "0", 1);
    ::setenv("CPM_LOG_ASYNC", "0", 1);

    const LogConfig cfg = LogConfig::FromEnvironment("MyApp");
    EXPECT_EQ(cfg.logDir, "/var/tmp/cpm_log");
    EXPECT_EQ(cfg.maxSizeBytes, 2u * 1024u * 1024u);
    EXPECT_EQ(cfg.maxFiles, 0u);
    EXPECT_FALSE(cfg.console);
    EXPECT_FALSE(cfg.async);
}

TEST_F(LogConfigTest, InvalidValuesKeepDefaults)
{
    ::setenv("CPM_LOG_DIR", "", 1);
    ::setenv("CPM_LOG_MAX_SIZE_MB", "abc", 1);
    ::setenv("CPM_LOG_MAX_FILES", "-3", 1);

    const LogConfig cfg = LogConfig::FromEnvironment("MyApp");
    EXPECT_EQ(cfg.logDir, "/opt/appdata/CPM/log");
    EXPECT_EQ(cfg.maxSizeBytes, 5u * 1024u * 1024u);
    EXPECT_EQ(cfg.maxFiles, 4u);

    ::setenv("CPM_LOG_MAX_SIZE_MB", "0", 1);
    EXPECT_EQ(LogConfig::FromEnvironment("MyApp").maxSizeBytes, 5u * 1024u * 1024u);
}

TEST_F(LogConfigTest, EqualityDetectsChanges)
{
    const LogConfig a = LogConfig::FromEnvironment("MyApp");
    LogConfig b = a;
    EXPECT_EQ(a, b);
    b.logDir = "/other";
    EXPECT_NE(a, b);
}
