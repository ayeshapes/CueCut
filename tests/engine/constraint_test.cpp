#include "cuecut/engine/constraint.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace cuecut::engine;

namespace {

const std::vector<ConstraintType>& hard_types() {
    static const std::vector<ConstraintType> v{
        ConstraintType::Availability,      ConstraintType::ContractWindow,
        ConstraintType::FixedDateAndLocks, ConstraintType::DailyHourLimit,
        ConstraintType::Turnaround,        ConstraintType::Dependencies,
        ConstraintType::DaylightWindow,    ConstraintType::PermitRestrictions,
        ConstraintType::EquipmentCapacity};
    return v;
}

const std::vector<ConstraintType>& soft_types() {
    static const std::vector<ConstraintType> v{
        ConstraintType::ActorIdleTime,    ConstraintType::CompanyMoves,
        ConstraintType::Overtime,         ConstraintType::PreferredDates,
        ConstraintType::LocationGrouping, ConstraintType::ScheduleDisruption};
    return v;
}

// A valid parameter bag for a type (the defaults are invalid for two types).
ConstraintParams valid_params(ConstraintType type) {
    switch (type) {
        case ConstraintType::DailyHourLimit:
            return DailyHourLimitParams{720, 60};
        case ConstraintType::Turnaround:
            return TurnaroundParams{660};
        default:
            return default_params(type);
    }
}

ConstraintSpec::Spec hard_spec(ConstraintType type, std::string tag = "c1") {
    ConstraintSpec::Spec s;
    s.type = type;
    s.strength = Strength::Hard;
    s.params = valid_params(type);
    s.tag = std::move(tag);
    return s;
}

ConstraintSpec::Spec soft_spec(ConstraintType type, std::string tag = "c1") {
    ConstraintSpec::Spec s;
    s.type = type;
    s.strength = Strength::Soft;
    s.params = valid_params(type);
    s.weight = 10;
    s.tag = std::move(tag);
    return s;
}

StatusCode code_of(ConstraintSpec::Spec s) {
    return ConstraintSpec::create(std::move(s)).status().code();
}

}  // namespace

TEST(ConstraintType, ProposalListsFifteenTypes) {
    EXPECT_EQ(hard_types().size() + soft_types().size(),
              static_cast<std::size_t>(kConstraintTypeCount));
    for (ConstraintType t : hard_types()) EXPECT_TRUE(is_known_type(t));
    for (ConstraintType t : soft_types()) EXPECT_TRUE(is_known_type(t));
    EXPECT_FALSE(is_known_type(static_cast<ConstraintType>(kConstraintTypeCount)));
}

TEST(ConstraintType, EveryTypeHasAUniqueStableName) {
    std::vector<std::string> names;
    for (int i = 0; i < kConstraintTypeCount; ++i) {
        names.emplace_back(constraint_type_name(static_cast<ConstraintType>(i)));
        EXPECT_NE(names.back(), "UNKNOWN");
    }
    std::sort(names.begin(), names.end());
    EXPECT_EQ(std::adjacent_find(names.begin(), names.end()), names.end());
    EXPECT_EQ(constraint_type_name(ConstraintType::DailyHourLimit), "DAILY_HOUR_LIMIT");
    EXPECT_EQ(constraint_type_name(static_cast<ConstraintType>(200)), "UNKNOWN");
}

TEST(ConstraintType, HardTypesAreHardOnlyAndSoftTypesSoftOnly) {
    for (ConstraintType t : hard_types()) {
        EXPECT_EQ(strength_policy(t), StrengthPolicy::HardOnly) << constraint_type_name(t);
        EXPECT_TRUE(allows_strength(t, Strength::Hard));
        EXPECT_FALSE(allows_strength(t, Strength::Soft));
    }
    for (ConstraintType t : soft_types()) {
        EXPECT_EQ(strength_policy(t), StrengthPolicy::SoftOnly) << constraint_type_name(t);
        EXPECT_TRUE(allows_strength(t, Strength::Soft));
        EXPECT_FALSE(allows_strength(t, Strength::Hard));
    }
}

TEST(ConstraintSpec, EveryHardTypeConstructs) {
    for (ConstraintType t : hard_types()) {
        const Result<ConstraintSpec> r = ConstraintSpec::create(hard_spec(t));
        ASSERT_TRUE(r.ok()) << constraint_type_name(t) << ": " << r.status().to_string();
        EXPECT_TRUE(r.value().is_hard());
        EXPECT_EQ(r.value().type(), t);
        EXPECT_EQ(r.value().weight(), 0);
        EXPECT_FALSE(r.value().rank().has_value());
    }
}

TEST(ConstraintSpec, EverySoftTypeConstructs) {
    for (ConstraintType t : soft_types()) {
        const Result<ConstraintSpec> r = ConstraintSpec::create(soft_spec(t));
        ASSERT_TRUE(r.ok()) << constraint_type_name(t) << ": " << r.status().to_string();
        EXPECT_FALSE(r.value().is_hard());
        EXPECT_EQ(r.value().weight(), 10);
    }
}

TEST(ConstraintSpec, KeepsParametersWeightRankAndTag) {
    ConstraintSpec::Spec s = soft_spec(ConstraintType::ActorIdleTime, "idle.main");
    s.params = ActorIdleTimeParams{true, false};
    s.weight = 25;
    s.rank = 2;
    const ConstraintSpec c = ConstraintSpec::create(s).value();
    ASSERT_NE(c.params_as<ActorIdleTimeParams>(), nullptr);
    EXPECT_TRUE(c.params_as<ActorIdleTimeParams>()->count_hold_days);
    EXPECT_FALSE(c.params_as<ActorIdleTimeParams>()->count_idle_hours);
    EXPECT_EQ(c.params_as<TurnaroundParams>(), nullptr);
    EXPECT_EQ(c.weight(), 25);
    EXPECT_EQ(c.rank(), std::optional<std::int32_t>{2});
    EXPECT_EQ(c.tag(), "idle.main");
}

TEST(ConstraintSpec, RejectsHardForSoftOnlyTypes) {
    for (ConstraintType t : soft_types()) {
        ConstraintSpec::Spec s = hard_spec(t);
        EXPECT_EQ(code_of(s), StatusCode::InvalidArgument) << constraint_type_name(t);
    }
}

TEST(ConstraintSpec, RejectsSoftForHardOnlyTypes) {
    for (ConstraintType t : hard_types()) {
        ConstraintSpec::Spec s = soft_spec(t);
        const Result<ConstraintSpec> r = ConstraintSpec::create(s);
        ASSERT_FALSE(r.ok()) << constraint_type_name(t);
        EXPECT_EQ(r.status().code(), StatusCode::InvalidArgument);
        EXPECT_NE(r.status().message().find("hard only"), std::string::npos);
    }
}

TEST(ConstraintSpec, RejectsUnknownTypeAndStrength) {
    ConstraintSpec::Spec s = hard_spec(ConstraintType::Availability);
    s.type = static_cast<ConstraintType>(200);
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
    s = hard_spec(ConstraintType::Availability);
    s.strength = static_cast<Strength>(7);
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
}

TEST(ConstraintSpec, RejectsParametersOfTheWrongKind) {
    ConstraintSpec::Spec s = hard_spec(ConstraintType::DailyHourLimit);
    s.params = TurnaroundParams{660};
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);

    s = hard_spec(ConstraintType::Turnaround);
    s.params = NoParams{};
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
}

TEST(ConstraintSpec, RejectsParametersOnTypesThatTakeNone) {
    ConstraintSpec::Spec s = hard_spec(ConstraintType::Dependencies);
    s.params = TurnaroundParams{600};
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
    s = soft_spec(ConstraintType::Overtime);
    s.params = ActorIdleTimeParams{};
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
}

TEST(ConstraintSpec, RejectsInvalidDailyHourLimits) {
    const std::vector<DailyHourLimitParams> bad{{0, 0}, {-1, 0}, {1441, 0}, {720, -1}, {1400, 100}};
    for (const DailyHourLimitParams& p : bad) {
        ConstraintSpec::Spec s = hard_spec(ConstraintType::DailyHourLimit);
        s.params = p;
        EXPECT_EQ(code_of(s), StatusCode::InvalidArgument)
            << p.max_minutes << "+" << p.allowed_overtime_minutes;
    }
    ConstraintSpec::Spec edge = hard_spec(ConstraintType::DailyHourLimit);
    edge.params = DailyHourLimitParams{1380, 60};  // exactly one day
    EXPECT_TRUE(ConstraintSpec::create(edge).ok());
}

TEST(ConstraintSpec, RejectsInvalidTurnaround) {
    for (int minutes : {0, -5, 1441}) {
        ConstraintSpec::Spec s = hard_spec(ConstraintType::Turnaround);
        s.params = TurnaroundParams{minutes};
        EXPECT_EQ(code_of(s), StatusCode::InvalidArgument) << minutes;
    }
}

TEST(ConstraintSpec, RejectsActorIdleTimeCountingNothing) {
    ConstraintSpec::Spec s = soft_spec(ConstraintType::ActorIdleTime);
    s.params = ActorIdleTimeParams{false, false};
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
}

TEST(ConstraintSpec, RejectsUnknownAvailabilityKind) {
    ConstraintSpec::Spec s = hard_spec(ConstraintType::Availability);
    s.params = AvailabilityParams{static_cast<ResourceKind>(9)};
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
}

TEST(ConstraintSpec, HardConstraintsHaveNoWeightOrRank) {
    ConstraintSpec::Spec s = hard_spec(ConstraintType::Dependencies);
    s.weight = 5;
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
    s = hard_spec(ConstraintType::Dependencies);
    s.rank = 1;
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
}

TEST(ConstraintSpec, SoftWeightMustBePositiveAndBounded) {
    for (std::int32_t w : {0, -1, kMaxWeight + 1}) {
        ConstraintSpec::Spec s = soft_spec(ConstraintType::Overtime);
        s.weight = w;
        EXPECT_EQ(code_of(s), StatusCode::InvalidArgument) << w;
    }
    for (std::int32_t w : {1, kMaxWeight}) {
        ConstraintSpec::Spec s = soft_spec(ConstraintType::Overtime);
        s.weight = w;
        EXPECT_TRUE(ConstraintSpec::create(s).ok()) << w;
    }
}

TEST(ConstraintSpec, SoftRankMayBeAbsentOrNonNegativeOnly) {
    ConstraintSpec::Spec s = soft_spec(ConstraintType::CompanyMoves);
    s.rank = -1;
    EXPECT_EQ(code_of(s), StatusCode::InvalidArgument);
    s.rank = 0;
    EXPECT_TRUE(ConstraintSpec::create(s).ok());
}

TEST(ConstraintSpec, RejectsMalformedTags) {
    const std::vector<std::string> bad{"",      "has space", "-leading",
                                       ".dot",  "slash/x",   "quote'",
                                       "tab\t", "ünï",       std::string(65, 'a')};
    for (const std::string& tag : bad) {
        ConstraintSpec::Spec s = hard_spec(ConstraintType::Dependencies, tag);
        EXPECT_EQ(code_of(s), StatusCode::InvalidArgument) << "'" << tag << "'";
    }
    for (const std::string& tag : {std::string("a"), std::string("turnaround:actor-12.v2_x"),
                                   std::string(64, 'z'), std::string("9lives")}) {
        EXPECT_TRUE(ConstraintSpec::create(hard_spec(ConstraintType::Dependencies, tag)).ok())
            << tag;
    }
}

TEST(ConstraintSpec, ErrorContextNamesTheTag) {
    ConstraintSpec::Spec s = soft_spec(ConstraintType::Overtime, "ot.rule");
    s.weight = 0;
    const Result<ConstraintSpec> r = ConstraintSpec::create(s);
    ASSERT_FALSE(r.ok());
    EXPECT_NE(r.status().context().value_or("").find("ot.rule"), std::string::npos);
}

TEST(ConstraintSet, AcceptsDistinctTagsInInsertionOrder) {
    ConstraintSet set;
    ASSERT_TRUE(
        set.add(ConstraintSpec::create(hard_spec(ConstraintType::Dependencies, "b")).value()).ok());
    ASSERT_TRUE(
        set.add(ConstraintSpec::create(soft_spec(ConstraintType::Overtime, "a")).value()).ok());
    ASSERT_EQ(set.size(), 2U);
    EXPECT_EQ(set.constraints()[0].tag(), "b");
    EXPECT_EQ(set.constraints()[1].tag(), "a");
    ASSERT_NE(set.find("a"), nullptr);
    EXPECT_EQ(set.find("a")->type(), ConstraintType::Overtime);
    EXPECT_EQ(set.find("missing"), nullptr);
}

TEST(ConstraintSet, RejectsADuplicateTagAndStaysUnchanged) {
    ConstraintSet set;
    ASSERT_TRUE(
        set.add(ConstraintSpec::create(hard_spec(ConstraintType::Dependencies, "same")).value())
            .ok());
    // Same tag, different type: still a duplicate.
    const Status dup =
        set.add(ConstraintSpec::create(soft_spec(ConstraintType::Overtime, "same")).value());
    EXPECT_EQ(dup.code(), StatusCode::AlreadyExists);
    EXPECT_EQ(set.size(), 1U);
    EXPECT_EQ(set.find("same")->type(), ConstraintType::Dependencies);
}

TEST(ConstraintSet, TagsAreCaseSensitive) {
    ConstraintSet set;
    ASSERT_TRUE(
        set.add(ConstraintSpec::create(hard_spec(ConstraintType::Dependencies, "Tag")).value())
            .ok());
    EXPECT_TRUE(
        set.add(ConstraintSpec::create(hard_spec(ConstraintType::Turnaround, "tag")).value()).ok());
}
