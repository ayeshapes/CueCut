#include "cuecut/importer/library_name.hpp"

#include <gtest/gtest.h>

TEST(ImporterLibraryName, ReportsItsOwnTargetName) {
    EXPECT_EQ(cuecut::importer::library_name(), "cuecut_importer");
}
