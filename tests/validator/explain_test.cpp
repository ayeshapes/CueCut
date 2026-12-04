// Explanation templates (ticket M4-29, docs/specs/validator.md). Golden text: each message is
// compared character for character, because the wording is the product. A user reads these without
// a developer next to them, so they name the scene, the day and the thing in conflict by external
// id or name, number days from 1, and carry no tag, index or slot number.
#include "cuecut/validator/explain.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

namespace {

using cuecut::validator::explain::Named;
namespace explain = cuecut::validator::explain;

// A day index of 2 is the third day of the project, and a person says "day 3".
TEST(Explain, DaysAreNumberedFromOne) {
    EXPECT_EQ(explain::day_text(0), "day 1");
    EXPECT_EQ(explain::day_text(2), "day 3");
    EXPECT_EQ(explain::day_text(41), "day 42");
}

TEST(Explain, AnUnavailableActorIsNamedWhenTheyHaveAName) {
    EXPECT_EQ(explain::actor_unavailable("S-104", 2, Named{"A-7", "Maya Khan"}),
              "Scene S-104 is on day 3, but Maya Khan is not available that day.");
}

TEST(Explain, AnUnavailableActorWithoutANameIsNamedByExternalId) {
    EXPECT_EQ(explain::actor_unavailable("SD", 1, Named{"A1", ""}),
              "Scene SD is on day 2, but actor A1 is not available that day.");
}

TEST(Explain, AnUnavailableLocationIsNamedWhenItHasAName) {
    EXPECT_EQ(explain::location_unavailable("S-210", 0, Named{"L-3", "Harbour Warehouse"}),
              "Scene S-210 is on day 1, but Harbour Warehouse is not available that day.");
}

TEST(Explain, AnUnavailableLocationWithoutANameIsNamedByExternalId) {
    EXPECT_EQ(explain::location_unavailable("SE", 1, Named{"L2", ""}),
              "Scene SE is on day 2, but location L2 is not available that day.");
}

TEST(Explain, AnActorOutsideTheContractIsNamedWhenTheyHaveAName) {
    EXPECT_EQ(explain::actor_outside_contract("S-104", 5, Named{"A-7", "Maya Khan"}),
              "Scene S-104 is on day 6, but Maya Khan is not under contract that day.");
}

TEST(Explain, AnActorOutsideTheContractWithoutANameIsNamedByExternalId) {
    EXPECT_EQ(explain::actor_outside_contract("SC", 2, Named{"A2", ""}),
              "Scene SC is on day 3, but actor A2 is not under contract that day.");
}

TEST(Explain, ADependencyShotLaterTheSameDayNamesBothScenes) {
    EXPECT_EQ(explain::dependency_later_same_day("SB", "SA", 0),
              "Scene SB is shot before scene SA on day 1, but SB needs SA to be shot first.");
}

TEST(Explain, ADependencyShotOnALaterDayNamesBothDays) {
    EXPECT_EQ(explain::dependency_on_later_day("SB", 0, "SA", 2),
              "Scene SB is on day 1, but it needs scene SA to be shot first, and SA is not shot "
              "until day 3.");
}

TEST(Explain, AnUnplacedSceneSaysItIsNotScheduled) {
    EXPECT_EQ(explain::unplaced("SC"), "Scene SC is not scheduled on any day.");
}

TEST(Explain, ADayThatRunsTooLongNamesTheSceneTheDayAndBothFigures) {
    EXPECT_EQ(explain::day_too_long("SE", 0, 360, 330),
              "Scene SE is on day 1, and with it the day's work takes 360 minutes, but at most "
              "330 minutes are allowed.");
}

TEST(Explain, ATurnaroundThatIsTooShortNamesTheActorBothDaysAndBothFigures) {
    EXPECT_EQ(explain::turnaround_too_short("SD", 1, Named{"A1", ""}, 0, 600, 660),
              "Scene SD is on day 2, but actor A1 wraps on day 1 and has only 600 minutes of rest "
              "before this call, and at least 660 minutes are required.");
    EXPECT_EQ(explain::turnaround_too_short("S-104", 4, Named{"A-7", "Maya Khan"}, 2, 659, 660),
              "Scene S-104 is on day 5, but Maya Khan wraps on day 3 and has only 659 minutes of "
              "rest before this call, and at least 660 minutes are required.");
}

TEST(Explain, ADayTheCompanyDoesNotWorkSaysSo) {
    EXPECT_EQ(explain::day_not_worked("SE", 4),
              "Scene SE is on day 5, but the company does not work that day.");
}

TEST(Explain, ASceneOutsideItsOwnDaylightRuleNamesTheSlotAndTheAllowedHours) {
    // 370 = 06:10, 430 = 07:10, 390 = 06:30, 1140 = 19:00; DayIdx 0 is "day 1".
    EXPECT_EQ(explain::outside_daylight("SD", 0, 370, 430, 390, 1140, std::nullopt),
              "Scene SD is on day 1 from 06:10 to 07:10, but its daylight rule allows it only from "
              "06:30 to 19:00.");
}

TEST(Explain, ASceneOutsideItsLocationsDaylightRuleNamesTheLocation) {
    EXPECT_EQ(explain::outside_daylight("SD", 2, 1125, 1186, 375, 1185, Named{"L2", ""}),
              "Scene SD is on day 3 from 18:45 to 19:46, but the daylight rule of location L2 "
              "allows it only from 06:15 to 19:45.");
    EXPECT_EQ(
        explain::outside_daylight("SD", 2, 1125, 1186, 375, 1185, Named{"L2", "Harbour Warehouse"}),
        "Scene SD is on day 3 from 18:45 to 19:46, but the daylight rule of Harbour "
        "Warehouse allows it only from 06:15 to 19:45.");
}

TEST(Explain, ARuleThatLeavesNoTimeSaysSoInsteadOfNamingAReversedWindow) {
    // 960 = 16:00 and 600 = 10:00: from after to.
    EXPECT_EQ(explain::outside_daylight("SZ", 0, 600, 660, 960, 600, std::nullopt),
              "Scene SZ is on day 1 from 10:00 to 11:00, but its daylight rule leaves no time that "
              "day.");
    EXPECT_EQ(explain::outside_daylight("SZ", 0, 600, 660, 960, 600, Named{"L2", ""}),
              "Scene SZ is on day 1 from 10:00 to 11:00, but the daylight rule of location L2 "
              "leaves no time that day.");
}

TEST(Explain, TheEndOfTheDayIsWrittenAs2400) {
    EXPECT_EQ(explain::outside_daylight("SD", 0, 1380, 1440, 0, 1200, std::nullopt),
              "Scene SD is on day 1 from 23:00 to 24:00, but its daylight rule allows it only from "
              "00:00 to 20:00.");
}

TEST(Explain, ADayWithNoSunriseAndSunsetSaysSo) {
    EXPECT_EQ(explain::no_daylight_data("SD", 2),
              "Scene SD is on day 3 and has a daylight rule, but the calendar has no sunrise and "
              "sunset for that day.");
}

TEST(Explain, ADayTheLocationsPermitDoesNotAllowNamesTheLocation) {
    EXPECT_EQ(explain::day_not_permitted("SD", 2, Named{"L2", ""}),
              "Scene SD is on day 3, but the permit for location L2 does not allow shooting that "
              "day.");
    EXPECT_EQ(explain::day_not_permitted("SD", 2, Named{"L2", "Harbour Warehouse"}),
              "Scene SD is on day 3, but the permit for Harbour Warehouse does not allow shooting "
              "that day.");
}

TEST(Explain, AnHourOutsideThePermitNamesTheSlotAndEveryPermittedWindow) {
    // 370 = 06:10, 430 = 07:10, 480 = 08:00, 720 = 12:00, 780 = 13:00, 1020 = 17:00.
    EXPECT_EQ(explain::outside_permit_hours("SD", 0, 370, 430, Named{"L2", ""}, {{480, 720}}),
              "Scene SD is on day 1 from 06:10 to 07:10, but the permit for location L2 allows "
              "shooting only from 08:00 to 12:00.");
    EXPECT_EQ(explain::outside_permit_hours("SD", 0, 370, 430, Named{"L2", "Harbour Warehouse"},
                                            {{480, 720}, {780, 1020}}),
              "Scene SD is on day 1 from 06:10 to 07:10, but the permit for Harbour Warehouse "
              "allows shooting only from 08:00 to 12:00 and from 13:00 to 17:00.");
}

// Every template, with and without a display name, for the scan below.
std::vector<std::string> every_message() {
    return {
        explain::actor_unavailable("SD", 1, Named{"A1", ""}),
        explain::actor_unavailable("S-104", 2, Named{"A-7", "Maya Khan"}),
        explain::location_unavailable("SE", 1, Named{"L2", ""}),
        explain::location_unavailable("S-210", 0, Named{"L-3", "Harbour Warehouse"}),
        explain::actor_outside_contract("SC", 2, Named{"A2", ""}),
        explain::actor_outside_contract("S-104", 5, Named{"A-7", "Maya Khan"}),
        explain::dependency_later_same_day("SB", "SA", 0),
        explain::dependency_on_later_day("SB", 0, "SA", 2),
        explain::unplaced("SC"),
        explain::day_too_long("SE", 0, 360, 330),
        explain::day_not_worked("SE", 4),
        explain::turnaround_too_short("SD", 1, Named{"A1", ""}, 0, 600, 660),
        explain::turnaround_too_short("S-104", 4, Named{"A-7", "Maya Khan"}, 2, 659, 660),
        explain::outside_daylight("SD", 0, 370, 430, 390, 1140, std::nullopt),
        explain::outside_daylight("SD", 2, 1125, 1186, 375, 1185, Named{"L2", ""}),
        explain::outside_daylight("SD", 2, 1125, 1186, 375, 1185, Named{"L2", "Harbour Warehouse"}),
        explain::outside_daylight("SZ", 0, 600, 660, 960, 600, std::nullopt),
        explain::no_daylight_data("SD", 2),
        explain::day_not_permitted("SD", 2, Named{"L2", ""}),
        explain::day_not_permitted("SD", 2, Named{"L2", "Harbour Warehouse"}),
        explain::outside_permit_hours("SD", 0, 370, 430, Named{"L2", ""}, {{480, 720}}),
        explain::outside_permit_hours("SD", 0, 370, 430, Named{"L2", "Harbour Warehouse"},
                                      {{480, 720}, {780, 1020}}),
    };
}

// Nothing a developer would have to translate: no tag prefix, no slot, index, null or "id=".
TEST(Explain, NoMessageUsesDeveloperVocabulary) {
    const std::vector<std::string> banned = {
        "tag", "index", "slot", "null", "id=", "idx", "constraint", "cuecut:", "day 0"};
    const std::vector<std::string> messages = every_message();
    ASSERT_EQ(messages.size(), 22U);  // 13 templates, 7 of them in more than one form
    for (const std::string& message : messages) {
        for (const std::string& word : banned) {
            EXPECT_EQ(message.find(word), std::string::npos) << '"' << word << "\" in: " << message;
        }
    }
}

// One sentence: starts with a capital, ends with one full stop, no line break.
TEST(Explain, EveryMessageIsOneSentenceEndingInAFullStop) {
    for (const std::string& message : every_message()) {
        ASSERT_FALSE(message.empty());
        EXPECT_TRUE(message.front() >= 'A' && message.front() <= 'Z') << message;
        EXPECT_EQ(message.back(), '.') << message;
        EXPECT_EQ(message.find('\n'), std::string::npos) << message;
        EXPECT_EQ(message.find(". "), std::string::npos) << "a second sentence in: " << message;
    }
}

}  // namespace
