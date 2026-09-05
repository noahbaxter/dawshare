#include <catch2/catch_test_macros.hpp>
#include "util/version_compare.h"

using plugin_util::isVersionNewer;

TEST_CASE("Equal versions are not newer", "[version]")
{
    CHECK_FALSE(isVersionNewer("0.1.0", "0.1.0"));
    CHECK_FALSE(isVersionNewer("1.2.3", "1.2.3"));
}

TEST_CASE("Older versions are not newer", "[version]")
{
    CHECK_FALSE(isVersionNewer("0.1.0", "0.2.0"));
    CHECK_FALSE(isVersionNewer("0.1.0", "0.1.1"));
    CHECK_FALSE(isVersionNewer("0.9.9", "1.0.0"));
}

TEST_CASE("Newer versions are detected", "[version]")
{
    CHECK(isVersionNewer("0.2.0", "0.1.0"));
    CHECK(isVersionNewer("0.1.1", "0.1.0"));
    CHECK(isVersionNewer("1.0.0", "0.9.9"));
    CHECK(isVersionNewer("2.0.0", "1.99.99"));
}

TEST_CASE("Missing parts parse as zero", "[version]")
{
    CHECK_FALSE(isVersionNewer("1.2", "1.2.0"));
    CHECK(isVersionNewer("1.2.1", "1.2"));
    CHECK(isVersionNewer("1", "0.9.9"));
}

TEST_CASE("Malformed and suffixed versions", "[version]")
{
    // Empty / junk parse to 0.0.0, so nothing is newer than a real version.
    CHECK_FALSE(isVersionNewer("", "0.1.0"));
    CHECK_FALSE(isVersionNewer("garbage", "0.1.0"));
    // Trailing suffix is ignored: 1.2.3-beta compares as 1.2.3.
    CHECK_FALSE(isVersionNewer("1.2.3-beta", "1.2.3"));
    CHECK(isVersionNewer("1.2.4-beta", "1.2.3"));
}
