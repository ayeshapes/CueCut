#include <gtest/gtest.h>

#include "cuecut/importer/library_name.hpp"

TEST(ImporterLibraryName, ReportsItsOwnTargetName) {
    EXPECT_EQ(cuecut::importer::library_name(), "cuecut_importer");
}
