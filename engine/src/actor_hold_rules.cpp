#include "cuecut/engine/actor_hold_rules.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/payment_rule.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

using json = nlohmann::json;

constexpr const char* kPaid = "paid";
constexpr const char* kHoldDayRate = "hold_day_rate";
constexpr const char* kThresholdDays = "threshold_days";
constexpr const char* kThresholdDayRate = "threshold_day_rate";

// ---- Config checks -------------------------------------------------------------------------

// A field `check_fields` has already accepted as an optional field that is present or absent but,
// when present, of its declared kind.
bool has_field(const json& config, const char* field) { return config.contains(field); }

// ---- Lines ---------------------------------------------------------------------------------

// A field the rule's own `check_config` made sure is there is not. Only a bug in a rule can get
// here, so it is an Internal error, never a default.
Status missing_field(const char* field) {
    return Status::error(StatusCode::Internal, "a validated payment config lacks a field",
                         std::string{"payment rule: field "} + field);
}

// One line for the single day `day`. InvalidArgument for the very last day index, which has no
// one-day range (a hold day is always before a worked day, so it never is that day).
Status add_hold_line(CostBreakdown& breakdown, const ActorWork& work, DayIdx day,
                     const Money& amount, std::string note) {
    const Result<DayIdx> next = add_days(day, 1);
    if (!next.ok()) {
        return next.status();
    }
    const Result<DayRange> range = DayRange::create(day, next.value());
    if (!range.ok()) {
        return range.status();
    }
    return breakdown.add_line(CostLineSpec{CostComponent::ActorHold, work.actor_id, range.value(),
                                           amount, std::move(note)});
}

// ---- Which held days are hold days ---------------------------------------------------------

// `day` is inside the contract window: on or after the start and on or before the stop, each only
// when set. Both ends are inclusive, as for `Actor`.
bool within_contract(const ActorWork& work, DayIdx day) noexcept {
    if (work.contract_start.has_value() && day.value() < work.contract_start->value()) {
        return false;
    }
    if (work.contract_stop.has_value() && day.value() > work.contract_stop->value()) {
        return false;
    }
    return true;
}

// ---- actor_hold ----------------------------------------------------------------------------

// The hold rate for every hold day, or the tier rate for the days of a run beyond the threshold.
class ActorHoldRule final : public PaymentRule {
public:
    ActorHoldRule() : PaymentRule(std::string{kActorHoldType}) {}

private:
    [[nodiscard]] std::optional<PaymentConfigError> check_config(
        const json& config) const noexcept override {
        const std::array<FieldSpec, 4> fields{{
            {kPaid, FieldKind::Boolean, true},
            {kHoldDayRate, FieldKind::Amount, true},
            {kThresholdDays, FieldKind::Integer, false},
            {kThresholdDayRate, FieldKind::Amount, false},
        }};
        if (std::optional<PaymentConfigError> error = check_fields(config, fields)) {
            return error;
        }
        // The threshold and its rate come together: one without the other is a half-written tier
        // that would price silently without it.
        const bool has_days = has_field(config, kThresholdDays);
        const bool has_rate = has_field(config, kThresholdDayRate);
        if (has_days != has_rate) {
            return PaymentConfigError{PaymentConfigErrorCode::MissingField,
                                      has_days ? kThresholdDayRate : kThresholdDays,
                                      "a threshold needs both threshold_days and "
                                      "threshold_day_rate"};
        }
        if (has_days) {
            const std::int64_t days = config.find(kThresholdDays)->get<std::int64_t>();
            if (days < 1) {
                return PaymentConfigError{
                    PaymentConfigErrorCode::InvalidValue, kThresholdDays,
                    "the threshold is a number of days of at least 1, found " +
                        std::to_string(days)};
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] Result<CostBreakdown> price(const PaymentConfig& config,
                                              const ActorWork& work) const noexcept override {
        const std::optional<bool> paid = config.flag(kPaid);
        if (!paid.has_value()) {
            return missing_field(kPaid);
        }
        const std::optional<Money> rate = config.amount(kHoldDayRate);
        if (!rate.has_value()) {
            return missing_field(kHoldDayRate);
        }
        // Absent together, or present together (`check_config`).
        const std::optional<std::int64_t> threshold = config.integer(kThresholdDays);
        const std::optional<Money> tier_rate = config.amount(kThresholdDayRate);
        if (threshold.has_value() != tier_rate.has_value()) {
            return missing_field(threshold.has_value() ? kThresholdDayRate : kThresholdDays);
        }

        CostBreakdown breakdown{config.currency()};
        if (!*paid || work.days_worked.empty()) {
            // Unpaid: nothing to charge. No worked day: no day lies between two worked days.
            return breakdown;
        }
        const std::int32_t first_worked = work.days_worked.front().value();
        const std::int32_t last_worked = work.days_worked.back().value();

        // `gap` is how many worked days come before the hold day just priced. A hold day has at
        // least one (it is after the first worked day), so 0 means "no hold day yet". Two hold days
        // with the same `gap` lie between the same two adjacent worked days: one run.
        std::size_t gap = 0;
        std::int64_t position = 0;  // the place of the hold day within its run, from 1
        std::size_t worked_before = 0;
        for (const DayIdx day : work.days_held) {
            // Not between two worked days, or not inside the contract: not a hold day, and not
            // counted. (days_held is sorted and shares no day with days_worked, so the day is
            // strictly between the first and the last worked day, or outside them.)
            if (day.value() < first_worked || day.value() > last_worked ||
                !within_contract(work, day)) {
                continue;
            }
            while (worked_before < work.days_worked.size() &&
                   work.days_worked[worked_before].value() < day.value()) {
                ++worked_before;
            }
            position = (worked_before == gap) ? position + 1 : 1;
            gap = worked_before;

            const bool beyond = threshold.has_value() && position > *threshold;
            const Money& amount = beyond ? *tier_rate : *rate;
            std::string note = "hold day " + std::to_string(position) + " in a row";
            if (beyond) {
                note += ", beyond " + std::to_string(*threshold) + " at the threshold rate";
            }
            if (Status s = add_hold_line(breakdown, work, day, amount, std::move(note)); !s.ok()) {
                return s;
            }
        }
        return breakdown;
    }
};

}  // namespace

Status register_actor_hold_rules(PaymentRuleRegistry& registry) noexcept {
    if (registry.find(kActorHoldType) != nullptr) {
        return Status::error(StatusCode::AlreadyExists,
                             "a payment rule with this type is already registered",
                             "actor hold rules: type=" + std::string{kActorHoldType});
    }
    return registry.add(std::make_unique<ActorHoldRule>());
}

}  // namespace cuecut::engine
