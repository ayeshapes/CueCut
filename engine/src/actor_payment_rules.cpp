#include "cuecut/engine/actor_payment_rules.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/payment_rule.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

using json = nlohmann::json;

constexpr std::int64_t kMinutesPerHour = 60;
// A day has 1440 minutes (ADR 0002), so no call or threshold can be longer than 24 hours. The
// bound also keeps hours * 60 far from overflow.
constexpr std::int64_t kMaxHours = kMinutesPerDay / kMinutesPerHour;
// A percentage is out of 100; with minutes out of 60 an overtime amount divides by 6000.
constexpr std::int64_t kMinPercent = 100;
constexpr std::int64_t kPercentTimesMinutesPerHour = kMinPercent * kMinutesPerHour;

// ---- Config checks -------------------------------------------------------------------------

// The integer in a field that `check_fields` has already accepted as a declared, present integer.
std::int64_t integer_of(const json& config, const char* field) noexcept {
    return config.find(field)->get<std::int64_t>();
}

std::optional<PaymentConfigError> invalid_value(const char* field, std::string message) {
    return PaymentConfigError{PaymentConfigErrorCode::InvalidValue, field, std::move(message)};
}

// A whole number of hours, 0 to 24.
std::optional<PaymentConfigError> check_hours(const json& config, const char* field) {
    const std::int64_t hours = integer_of(config, field);
    if (hours < 0 || hours > kMaxHours) {
        return invalid_value(field, "hours must be from 0 to 24, found " + std::to_string(hours));
    }
    return std::nullopt;
}

// ---- Money ---------------------------------------------------------------------------------

// rate * minutes / 60, rounded half up to a whole minor unit. The product is exact (checked for
// overflow), so the only rounding is the one division.
Result<Money> pay_for_minutes(const Money& rate, std::int64_t minutes) {
    const Result<Money> product = multiply(rate, minutes);
    if (!product.ok()) {
        return product.status();
    }
    return divide(product.value(), kMinutesPerHour, RoundingMode::HalfUp);
}

// rate * minutes * percent / (60 * 100), rounded half up: one rounding for the whole amount.
Result<Money> overtime_pay_for_minutes(const Money& rate, std::int64_t minutes,
                                       std::int64_t percent) {
    const Result<Money> by_minutes = multiply(rate, minutes);
    if (!by_minutes.ok()) {
        return by_minutes.status();
    }
    const Result<Money> by_percent = multiply(by_minutes.value(), percent);
    if (!by_percent.ok()) {
        return by_percent.status();
    }
    return divide(by_percent.value(), kPercentTimesMinutesPerHour, RoundingMode::HalfUp);
}

// ---- Lines ---------------------------------------------------------------------------------

// One line for the single day `day`. InvalidArgument for the very last day index, which has no
// one-day range.
Status add_day_line(CostBreakdown& breakdown, const ActorWork& work, DayIdx day,
                    CostComponent component, const Money& amount, std::string note) {
    const Result<DayIdx> next = add_days(day, 1);
    if (!next.ok()) {
        return next.status();
    }
    const Result<DayRange> range = DayRange::create(day, next.value());
    if (!range.ok()) {
        return range.status();
    }
    return breakdown.add_line(
        CostLineSpec{component, work.actor_id, range.value(), amount, std::move(note)});
}

// ---- Hours ---------------------------------------------------------------------------------

struct WorkedDay {
    DayIdx day;
    std::int64_t on_call_minutes;  // first scene start to last scene end, > 0
};

// The minutes the actor is on call on each worked day: from the start of that day's first scene
// to the end of its last, gaps between scenes included (the actor is held on set between them).
// `work` has passed `check_work`, so the scenes of each day are non-empty, ordered, non-empty
// intervals; what is left to check is that every worked day has scene times.
Result<std::vector<WorkedDay>> on_call_minutes(const ActorWork& work) {
    std::vector<WorkedDay> days;
    days.reserve(work.days_worked.size());
    for (std::size_t i = 0; i < work.days_worked.size(); ++i) {
        const DayIdx day = work.days_worked[i];
        // scene_times is increasing and holds only worked days, so the first index where it
        // differs from days_worked is the first worked day without times.
        if (i >= work.scene_times.size() || work.scene_times[i].day != day) {
            return Status::error(
                StatusCode::InvalidArgument,
                "an hourly rule needs the scene times of every worked day",
                "payment rule: actor " + work.actor_id + ", day=" + std::to_string(day.value()));
        }
        const std::vector<Interval>& scenes = work.scene_times[i].scenes;
        days.push_back(WorkedDay{
            day, std::int64_t{scenes.back().end().value()} - scenes.front().start().value()});
    }
    return days;
}

// A field the rule's own `check_config` made sure is there is not. Only a bug in a rule can get
// here, so it is an Internal error, never a default.
Status missing_field(const char* field) {
    return Status::error(StatusCode::Internal, "a validated payment config lacks a field",
                         std::string{"payment rule: field "} + field);
}

// ---- flat_daily ----------------------------------------------------------------------------

// The day rate for every worked day, whatever the hours.
class FlatDailyRule final : public PaymentRule {
public:
    FlatDailyRule() : PaymentRule(std::string{kFlatDailyType}) {}

private:
    [[nodiscard]] std::optional<PaymentConfigError> check_config(
        const json& config) const noexcept override {
        const std::array<FieldSpec, 1> fields{{{"day_rate", FieldKind::Amount, true}}};
        return check_fields(config, fields);
    }

    [[nodiscard]] Result<CostBreakdown> price(const PaymentConfig& config,
                                              const ActorWork& work) const noexcept override {
        const std::optional<Money> day_rate = config.amount("day_rate");
        if (!day_rate.has_value()) {
            return missing_field("day_rate");
        }
        CostBreakdown breakdown{config.currency()};
        for (const DayIdx day : work.days_worked) {
            if (Status s = add_day_line(breakdown, work, day, CostComponent::ActorWorking,
                                        *day_rate, "flat day rate");
                !s.ok()) {
                return s;
            }
        }
        return breakdown;
    }
};

// ---- hourly and hourly_overtime ------------------------------------------------------------

// Overtime starts after `threshold_minutes` on call and is paid at `percent` of the hourly rate.
struct OvertimeTerms {
    std::int64_t threshold_minutes;
    std::int64_t percent;
};

// The terms of a rule that has no overtime. A day is at most 1440 minutes, so no day is ever
// above this threshold and the overtime formula below reduces to plain hourly pay.
constexpr OvertimeTerms kNoOvertime{std::numeric_limits<std::int64_t>::max(), kMinPercent};

// Prices every worked day by the hour. For a day on call `span` minutes, with the minimum call
// `min_call` and the overtime threshold `limit`:
//
//   overtime = max(0, span - limit)
//   billed   = max(min(span, limit), min_call)        (the straight-time minutes)
//
// With no overtime `limit` is out of reach and billed = max(span, min_call). The billed minutes
// are paid at the hourly rate and the overtime minutes at the rate times the percentage. Each
// amount is rounded half up once, per day, and the rounded amounts are added.
Result<CostBreakdown> price_hourly(const PaymentConfig& config, const ActorWork& work,
                                   const OvertimeTerms& overtime) {
    const std::optional<Money> rate = config.amount("hourly_rate");
    if (!rate.has_value()) {
        return missing_field("hourly_rate");
    }
    const std::optional<std::int64_t> min_call_hours = config.integer("min_call_hours");
    if (!min_call_hours.has_value()) {
        return missing_field("min_call_hours");
    }
    const Result<std::vector<WorkedDay>> days = on_call_minutes(work);
    if (!days.ok()) {
        return days.status();
    }
    CostBreakdown breakdown{config.currency()};
    const std::int64_t min_call = *min_call_hours * kMinutesPerHour;

    for (const WorkedDay& worked : days.value()) {
        const std::int64_t over =
            std::max<std::int64_t>(0, worked.on_call_minutes - overtime.threshold_minutes);
        const std::int64_t billed =
            std::max(std::min(worked.on_call_minutes, overtime.threshold_minutes), min_call);

        const Result<Money> straight = pay_for_minutes(*rate, billed);
        if (!straight.ok()) {
            return straight.status();
        }
        if (Status s = add_day_line(breakdown, work, worked.day, CostComponent::ActorWorking,
                                    straight.value(),
                                    std::to_string(worked.on_call_minutes) + " min on call, " +
                                        std::to_string(billed) + " min billed at the hourly rate");
            !s.ok()) {
            return s;
        }

        if (over > 0) {
            const Result<Money> extra = overtime_pay_for_minutes(*rate, over, overtime.percent);
            if (!extra.ok()) {
                return extra.status();
            }
            if (Status s = add_day_line(breakdown, work, worked.day, CostComponent::Overtime,
                                        extra.value(),
                                        std::to_string(over) + " min over " +
                                            std::to_string(overtime.threshold_minutes) +
                                            " min at " + std::to_string(overtime.percent) + "%");
                !s.ok()) {
                return s;
            }
        }
    }
    return breakdown;
}

// The hourly rate for the hours on call, with a minimum call.
class HourlyRule final : public PaymentRule {
public:
    HourlyRule() : PaymentRule(std::string{kHourlyType}) {}

private:
    [[nodiscard]] std::optional<PaymentConfigError> check_config(
        const json& config) const noexcept override {
        const std::array<FieldSpec, 2> fields{{
            {"hourly_rate", FieldKind::Amount, true},
            {"min_call_hours", FieldKind::Integer, true},
        }};
        if (std::optional<PaymentConfigError> error = check_fields(config, fields)) {
            return error;
        }
        return check_hours(config, "min_call_hours");
    }

    [[nodiscard]] Result<CostBreakdown> price(const PaymentConfig& config,
                                              const ActorWork& work) const noexcept override {
        return price_hourly(config, work, kNoOvertime);
    }
};

// The hourly rate with a minimum call, and a multiplier on the hours above a daily threshold.
class HourlyOvertimeRule final : public PaymentRule {
public:
    HourlyOvertimeRule() : PaymentRule(std::string{kHourlyOvertimeType}) {}

private:
    [[nodiscard]] std::optional<PaymentConfigError> check_config(
        const json& config) const noexcept override {
        const std::array<FieldSpec, 4> fields{{
            {"hourly_rate", FieldKind::Amount, true},
            {"min_call_hours", FieldKind::Integer, true},
            {"overtime_threshold_hours", FieldKind::Integer, true},
            {"overtime_multiplier_percent", FieldKind::Integer, true},
        }};
        if (std::optional<PaymentConfigError> error = check_fields(config, fields)) {
            return error;
        }
        if (std::optional<PaymentConfigError> error = check_hours(config, "min_call_hours")) {
            return error;
        }
        if (std::optional<PaymentConfigError> error =
                check_hours(config, "overtime_threshold_hours")) {
            return error;
        }
        if (integer_of(config, "min_call_hours") > integer_of(config, "overtime_threshold_hours")) {
            return invalid_value("min_call_hours",
                                 "the minimum call must not be longer than the overtime threshold");
        }
        const std::int64_t percent = integer_of(config, "overtime_multiplier_percent");
        if (percent < kMinPercent) {
            return invalid_value(
                "overtime_multiplier_percent",
                "the multiplier is a percentage of at least 100, found " + std::to_string(percent));
        }
        return std::nullopt;
    }

    [[nodiscard]] Result<CostBreakdown> price(const PaymentConfig& config,
                                              const ActorWork& work) const noexcept override {
        const std::optional<std::int64_t> threshold_hours =
            config.integer("overtime_threshold_hours");
        if (!threshold_hours.has_value()) {
            return missing_field("overtime_threshold_hours");
        }
        const std::optional<std::int64_t> percent = config.integer("overtime_multiplier_percent");
        if (!percent.has_value()) {
            return missing_field("overtime_multiplier_percent");
        }
        return price_hourly(config, work,
                            OvertimeTerms{*threshold_hours * kMinutesPerHour, *percent});
    }
};

}  // namespace

Status register_actor_payment_rules(PaymentRuleRegistry& registry) noexcept {
    for (const std::string_view type : {kFlatDailyType, kHourlyType, kHourlyOvertimeType}) {
        if (registry.find(type) != nullptr) {
            return Status::error(StatusCode::AlreadyExists,
                                 "a payment rule with this type is already registered",
                                 "actor payment rules: type=" + std::string{type});
        }
    }
    if (Status s = registry.add(std::make_unique<FlatDailyRule>()); !s.ok()) {
        return s;
    }
    if (Status s = registry.add(std::make_unique<HourlyRule>()); !s.ok()) {
        return s;
    }
    return registry.add(std::make_unique<HourlyOvertimeRule>());
}

}  // namespace cuecut::engine
