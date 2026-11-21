#include <gtest/gtest.h>

#include "cuecut/engine/library_name.hpp"

TEST(EngineLibraryName, ReportsItsOwnTargetName) {
    EXPECT_EQ(cuecut::engine::library_name(), "cuecut_engine");
}
