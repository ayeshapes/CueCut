#include "cuecut/engine/scene.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

using cuecut::engine::ActorIdx;
using cuecut::engine::DateRestrictions;
using cuecut::engine::DayIdx;
using cuecut::engine::DaylightWindow;
using cuecut::engine::DayNight;
using cuecut::engine::DayRange;
using cuecut::engine::InteriorExterior;
using cuecut::engine::LocationIdx;
using cuecut::engine::Scene;
using cuecut::engine::SceneIdx;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;

namespace {

DayRange days(int start, int end) { return DayRange::create(DayIdx{start}, DayIdx{end}).value(); }

Scene valid_scene() {
    Scene scene;
    scene.external_id = "S-101";
    scene.description = "Kitchen, morning argument";
    scene.location = LocationIdx{0};
    scene.actors = {ActorIdx{0}, ActorIdx{2}};
    scene.page_eighths = 11;
    scene.interior_exterior = InteriorExterior::Interior;
    scene.day_night = DayNight::Day;
    scene.duration_minutes = 90;
    scene.date_restrictions.permitted = {days(3, 10)};
    scene.date_restrictions.prohibited = {days(5, 6)};
    scene.priority = 4;
    scene.daylight = DaylightWindow{30, 60};
    scene.special_requirements = {"stunt coordinator"};
    scene.dependencies = {SceneIdx{3}};
    return scene;
}

// The scene must be rejected with InvalidArgument, a message naming the field,
// and a context that names the scene.
void expect_invalid(const Scene& scene, std::string_view message_part) {
    const Status status = scene.validate();
    EXPECT_FALSE(status.ok());
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_NE(status.message().find(message_part), std::string::npos)
        << "message was: " << status.message();
    EXPECT_NE(status.context().value_or("").find("scene S-101"), std::string::npos)
        << "context was: " << status.context().value_or("");
}

}  // namespace

TEST(SceneValidate, AcceptsAFullyPopulatedScene) { EXPECT_TRUE(valid_scene().validate().ok()); }

TEST(SceneValidate, AcceptsAMinimalScene) {
    Scene scene;
    scene.external_id = "S-1";
    scene.location = LocationIdx{0};
    scene.duration_minutes = 1;
    EXPECT_TRUE(scene.validate().ok());
}

TEST(SceneValidate, AcceptsZeroPages) {
    Scene scene = valid_scene();
    scene.page_eighths = 0;
    EXPECT_TRUE(scene.validate().ok());
}

TEST(SceneValidate, AcceptsEveryInteriorExteriorAndDayNightValue) {
    for (const auto ie : {InteriorExterior::Interior, InteriorExterior::Exterior}) {
        for (const auto dn : {DayNight::Day, DayNight::Night}) {
            Scene scene = valid_scene();
            scene.interior_exterior = ie;
            scene.day_night = dn;
            EXPECT_TRUE(scene.validate().ok());
        }
    }
}

TEST(SceneValidate, RejectsAnEmptyExternalId) {
    Scene scene = valid_scene();
    scene.external_id.clear();
    const Status status = scene.validate();
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_EQ(status.message(), "external id must not be empty");
}

TEST(SceneValidate, RejectsAnUnsetLocation) {
    Scene scene = valid_scene();
    scene.location = LocationIdx{};
    expect_invalid(scene, "location reference must be set");
}

TEST(SceneValidate, RejectsAnInvalidActorReference) {
    Scene scene = valid_scene();
    scene.actors = {ActorIdx{0}, ActorIdx{-4}};
    expect_invalid(scene, "actor reference must be a valid index");
    EXPECT_EQ(scene.validate().context().value_or(""), "scene S-101: actors[1]=-4");
}

TEST(SceneValidate, RejectsAnActorListedTwice) {
    Scene scene = valid_scene();
    scene.actors = {ActorIdx{2}, ActorIdx{0}, ActorIdx{2}};
    expect_invalid(scene, "actor must not be listed twice");
}

TEST(SceneValidate, RejectsNegativePageEighths) {
    Scene scene = valid_scene();
    scene.page_eighths = -1;
    expect_invalid(scene, "page count must be non-negative eighths");
}

TEST(SceneValidate, RejectsAnUnknownInteriorExteriorValue) {
    Scene scene = valid_scene();
    scene.interior_exterior = static_cast<InteriorExterior>(9);
    expect_invalid(scene, "interior/exterior must be a known value");
}

TEST(SceneValidate, RejectsAnUnknownDayNightValue) {
    Scene scene = valid_scene();
    scene.day_night = static_cast<DayNight>(9);
    expect_invalid(scene, "day/night must be a known value");
}

TEST(SceneValidate, RejectsZeroDuration) {
    Scene scene = valid_scene();
    scene.duration_minutes = 0;
    expect_invalid(scene, "duration must be positive minutes");
}

TEST(SceneValidate, RejectsNegativeDuration) {
    Scene scene = valid_scene();
    scene.duration_minutes = -30;
    expect_invalid(scene, "duration must be positive minutes");
}

TEST(SceneValidate, RejectsAnEmptyPermittedRange) {
    Scene scene = valid_scene();
    scene.date_restrictions.permitted = {days(3, 10), days(7, 7)};
    expect_invalid(scene, "permitted date range must be a non-empty range of valid days");
}

// A reversed or negative range can no longer be put in the restrictions: DayRange::create refuses
// to build it (time_model_test.cpp). What validate() still refuses is the empty range.
TEST(SceneValidate, RejectsAnEmptyProhibitedRange) {
    Scene scene = valid_scene();
    scene.date_restrictions.prohibited = {days(4, 4)};
    expect_invalid(scene, "prohibited date range must be a non-empty range of valid days");
}

TEST(SceneValidate, RejectsANegativeDaylightOffset) {
    Scene scene = valid_scene();
    scene.daylight = DaylightWindow{-1, 60};
    expect_invalid(scene, "daylight window offsets must be between 0 and 1440 minutes");
}

TEST(SceneValidate, RejectsADaylightOffsetLongerThanADay) {
    Scene scene = valid_scene();
    scene.daylight = DaylightWindow{30, 1441};
    expect_invalid(scene, "daylight window offsets must be between 0 and 1440 minutes");
}

TEST(SceneValidate, RejectsAnEmptySpecialRequirement) {
    Scene scene = valid_scene();
    scene.special_requirements = {"stunt coordinator", ""};
    expect_invalid(scene, "special requirement must not be empty");
}

TEST(SceneValidate, RejectsAnInvalidDependencyReference) {
    Scene scene = valid_scene();
    scene.dependencies = {SceneIdx{}};
    expect_invalid(scene, "dependency reference must be a valid index");
}

TEST(SceneValidate, RejectsADependencyListedTwice) {
    Scene scene = valid_scene();
    scene.dependencies = {SceneIdx{3}, SceneIdx{1}, SceneIdx{3}};
    expect_invalid(scene, "dependency must not be listed twice");
}

TEST(SceneValidate, ReportsTheFirstProblemWhenSeveralExist) {
    Scene scene = valid_scene();
    scene.duration_minutes = 0;
    scene.page_eighths = -1;
    EXPECT_EQ(scene.validate().message(), "page count must be non-negative eighths");
}

TEST(SceneValidate, NamesAnUnnamedSceneInTheContext) {
    Scene scene = valid_scene();
    scene.external_id.clear();
    EXPECT_EQ(scene.validate().context().value_or(""), "scene <no id>");
}

TEST(DateRestrictionsAllows, PermitsEveryDayWhenUnrestricted) {
    const DateRestrictions none;
    EXPECT_TRUE(none.allows(DayIdx{0}));
    EXPECT_TRUE(none.allows(DayIdx{9999}));
}

TEST(DateRestrictionsAllows, LimitsDaysToThePermittedRanges) {
    DateRestrictions restrictions;
    restrictions.permitted = {days(3, 5), days(10, 11)};
    EXPECT_FALSE(restrictions.allows(DayIdx{2}));
    EXPECT_TRUE(restrictions.allows(DayIdx{3}));
    EXPECT_TRUE(restrictions.allows(DayIdx{4}));
    EXPECT_FALSE(restrictions.allows(DayIdx{5}));
    EXPECT_TRUE(restrictions.allows(DayIdx{10}));
    EXPECT_FALSE(restrictions.allows(DayIdx{11}));
}

TEST(DateRestrictionsAllows, ExcludesProhibitedDaysWhenNothingIsPermittedExplicitly) {
    DateRestrictions restrictions;
    restrictions.prohibited = {days(4, 6)};
    EXPECT_TRUE(restrictions.allows(DayIdx{3}));
    EXPECT_FALSE(restrictions.allows(DayIdx{4}));
    EXPECT_FALSE(restrictions.allows(DayIdx{5}));
    EXPECT_TRUE(restrictions.allows(DayIdx{6}));
}

TEST(DateRestrictionsAllows, LetsProhibitedWinOverPermitted) {
    DateRestrictions restrictions;
    restrictions.permitted = {days(3, 10)};
    restrictions.prohibited = {days(5, 6)};
    EXPECT_TRUE(restrictions.allows(DayIdx{4}));
    EXPECT_FALSE(restrictions.allows(DayIdx{5}));
    EXPECT_TRUE(restrictions.allows(DayIdx{6}));
}
