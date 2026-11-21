#include "cuecut/engine/library_name.hpp"

#include <gtest/gtest.h>

TEST(EngineLibraryName, ReportsItsOwnTargetName) {
    EXPECT_EQ(cuecut::engine::library_name(), "cuecut_engine");
}
