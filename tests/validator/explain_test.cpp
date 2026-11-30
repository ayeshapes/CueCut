// Explanation templates (ticket M4-29, docs/specs/validator.md). Golden text: each message is
// compared character for character, because the wording is the product. A user reads these without
// a developer next to them, so they name the scene, the day and the thing in conflict by external
// id or name, number days from 1, and carry no tag, index or slot number.
#include "cuecut/validator/explain.hpp"

#include <gtest/gtest.h>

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
    };
}

// Nothing a developer would have to translate: no tag prefix, no slot, index, null or "id=".
TEST(Explain, NoMessageUsesDeveloperVocabulary) {
    const std::vector<std::string> banned = {
        "tag", "index", "slot", "null", "id=", "idx", "constraint", "cuecut:", "day 0"};
    const std::vector<std::string> messages = every_message();
    ASSERT_EQ(messages.size(), 9U);  // 6 templates, 3 of them in a named and an unnamed form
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
