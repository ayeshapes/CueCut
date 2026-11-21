#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "fixtures.hpp"

TEST(FixturePath, ResolvesAnExistingFixtureFile) {
    const auto path = cuecut::testing::fixture_path("sample.txt");
    ASSERT_TRUE(std::filesystem::exists(path)) << path;

    std::ifstream in{path};
    std::string line;
    std::getline(in, line);
    EXPECT_EQ(line, "cuecut fixture");
}

TEST(FixturesDir, PointsAtTheFixturesDirectory) {
    EXPECT_TRUE(std::filesystem::is_directory(cuecut::testing::fixtures_dir()));
}
