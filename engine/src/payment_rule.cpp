#include "cuecut/engine/payment_rule.hpp"

#include <algorithm>
#include <exception>
#include <limits>
#include <nlohmann/json.hpp>
#include <utility>

namespace cuecut::engine {

namespace {

using json = nlohmann::json;

constexpr std::int64_t kInt64Max = std::numeric_limits<std::int64_t>::max();

PaymentConfigError config_error(PaymentConfigErrorCode code, std::string field,
                                std::string message) {
    return PaymentConfigError{code, std::move(field), std::move(message)};
}

const json* find_field(const json& config, std::string_view name) {
    if (!config.is_object()) {
        return nullptr;
    }
    const auto it = config.find(std::string{name});
    return it == config.end() ? nullptr : &*it;
}

bool is_kind(const json& value, FieldKind kind) {
    switch (kind) {
        case FieldKind::String:
            return value.is_string();
        case FieldKind::Integer:
        case FieldKind::Amount:
            return value.is_number_integer();
        case FieldKind::Boolean:
            return value.is_boolean();
    }
    return false;
}

const char* kind_description(FieldKind kind) {
    switch (kind) {
        case FieldKind::String:
            return "a string";
        case FieldKind::Integer:
            return "an integer";
        case FieldKind::Boolean:
            return "true or false";
        case FieldKind::Amount:
            return "an integer number of minor units";
    }
    return "a value";
}

// A JSON integer too large for int64 (nlohmann keeps it as unsigned).
bool beyond_int64(const json& value) {
    return value.is_number_unsigned() && value.get<std::uint64_t>() > std::uint64_t{kInt64Max};
}

Status work_error(std::string message, const std::string& actor) {
    return Status::error(StatusCode::InvalidArgument, std::move(message),
                         "payment rule: actor " + actor);
}

// Valid days, strictly increasing.
Status check_days(const std::vector<DayIdx>& days, const char* list, const std::string& actor) {
    for (std::size_t i = 0; i < days.size(); ++i) {
        if (!days[i].valid()) {
            return work_error(std::string{list} + " holds a day that is not valid", actor);
        }
        if (i > 0 && days[i - 1].value() >= days[i].value()) {
            return work_error(std::string{list} + " must be strictly increasing, without repeats",
                              actor + ", day=" + std::to_string(days[i].value()));
        }
    }
    return Status{};
}

// `scene_times`, when given: days increasing and worked, every day with scenes, the scenes of a
// day non-empty, in order, not overlapping. Runs after `days_worked` has been checked (sorted).
Status check_scene_times(const ActorWork& work) {
    for (std::size_t i = 0; i < work.scene_times.size(); ++i) {
        const ActorDayScenes& entry = work.scene_times[i];
        if (!entry.day.valid()) {
            return work_error("scene_times holds a day that is not valid", work.actor_id);
        }
        const std::string where = work.actor_id + ", day=" + std::to_string(entry.day.value());
        if (i > 0 && work.scene_times[i - 1].day.value() >= entry.day.value()) {
            return work_error("scene_times must be strictly increasing by day, without repeats",
                              where);
        }
        if (!std::binary_search(work.days_worked.begin(), work.days_worked.end(), entry.day)) {
            return work_error("scene_times has a day that is not in days_worked", where);
        }
        if (entry.scenes.empty()) {
            return work_error("a worked day needs at least one scene", where);
        }
        for (std::size_t j = 0; j < entry.scenes.size(); ++j) {
            if (entry.scenes[j].empty()) {
                return work_error("a scene must last at least one minute", where);
            }
            if (j > 0 && entry.scenes[j - 1].end() > entry.scenes[j].start()) {
                return work_error("the scenes of a day must be in order and must not overlap",
                                  where);
            }
        }
    }
    return Status{};
}

// The contract window, when given: each end a valid day, the stop not before the start (equal is a
// one-day contract).
Status check_contract_window(const ActorWork& work) {
    if (work.contract_start.has_value() && !work.contract_start->valid()) {
        return work_error("contract_start is not a valid day", work.actor_id);
    }
    if (work.contract_stop.has_value() && !work.contract_stop->valid()) {
        return work_error("contract_stop is not a valid day", work.actor_id);
    }
    if (work.contract_start.has_value() && work.contract_stop.has_value() &&
        work.contract_stop->value() < work.contract_start->value()) {
        return work_error("the contract stops before it starts",
                          work.actor_id +
                              ", start=" + std::to_string(work.contract_start->value()) +
                              ", stop=" + std::to_string(work.contract_stop->value()));
    }
    return Status{};
}

Status check_work(const ActorWork& work) {
    if (work.actor_id.empty()) {
        return Status::error(StatusCode::InvalidArgument, "an actor id must not be empty",
                             "payment rule");
    }
    if (Status s = check_days(work.days_worked, "days_worked", work.actor_id); !s.ok()) {
        return s;
    }
    if (Status s = check_days(work.days_held, "days_held", work.actor_id); !s.ok()) {
        return s;
    }
    if (Status s = check_contract_window(work); !s.ok()) {
        return s;
    }
    if (Status s = check_scene_times(work); !s.ok()) {
        return s;
    }
    std::size_t w = 0;
    std::size_t h = 0;
    while (w < work.days_worked.size() && h < work.days_held.size()) {
        const std::int32_t worked = work.days_worked[w].value();
        const std::int32_t held = work.days_held[h].value();
        if (worked == held) {
            return work_error("a day cannot be both worked and held",
                              work.actor_id + ", day=" + std::to_string(worked));
        }
        if (worked < held) {
            ++w;
        } else {
            ++h;
        }
    }
    return Status{};
}

}  // namespace

// ---- Errors --------------------------------------------------------------------------------

std::string_view payment_config_error_name(PaymentConfigErrorCode code) noexcept {
    switch (code) {
        case PaymentConfigErrorCode::UnknownType:
            return "UNKNOWN_RULE_TYPE";
        case PaymentConfigErrorCode::MissingField:
            return "MISSING_FIELD";
        case PaymentConfigErrorCode::WrongType:
            return "WRONG_TYPE";
        case PaymentConfigErrorCode::NegativeAmount:
            return "NEGATIVE_AMOUNT";
        case PaymentConfigErrorCode::InvalidValue:
            return "INVALID_VALUE";
        case PaymentConfigErrorCode::UnknownField:
            return "UNKNOWN_FIELD";
    }
    return "UNKNOWN";
}

Status PaymentConfigError::to_status() const noexcept {
    return Status::error(StatusCode::InvalidArgument, message, "payment config: " + field);
}

const PaymentConfig& PaymentConfigResult::value() const& noexcept {
    if (!ok()) {
        std::terminate();
    }
    return *std::get_if<PaymentConfig>(&state_);
}

const PaymentConfigError& PaymentConfigResult::error() const& noexcept {
    if (ok()) {
        std::terminate();
    }
    return *std::get_if<PaymentConfigError>(&state_);
}

Status PaymentConfigResult::status() const noexcept {
    return ok() ? Status{} : error().to_status();
}

// ---- PaymentConfig -------------------------------------------------------------------------

std::optional<Money> PaymentConfig::amount(std::string_view field) const noexcept {
    const nlohmann::json* value = find_field(*json_, field);
    if (value == nullptr || !value->is_number_integer() || beyond_int64(*value)) {
        return std::nullopt;
    }
    return Money{value->get<std::int64_t>(), currency_};
}

std::optional<std::int64_t> PaymentConfig::integer(std::string_view field) const noexcept {
    const nlohmann::json* value = find_field(*json_, field);
    if (value == nullptr || !value->is_number_integer() || beyond_int64(*value)) {
        return std::nullopt;
    }
    return value->get<std::int64_t>();
}

std::optional<std::string> PaymentConfig::text(std::string_view field) const noexcept {
    const nlohmann::json* value = find_field(*json_, field);
    if (value == nullptr || !value->is_string()) {
        return std::nullopt;
    }
    return value->get<std::string>();
}

std::optional<bool> PaymentConfig::flag(std::string_view field) const noexcept {
    const nlohmann::json* value = find_field(*json_, field);
    if (value == nullptr || !value->is_boolean()) {
        return std::nullopt;
    }
    return value->get<bool>();
}

// ---- Field checks --------------------------------------------------------------------------

std::optional<PaymentConfigError> check_fields(const json& config,
                                               std::span<const FieldSpec> fields) noexcept {
    if (!config.is_object()) {
        return config_error(
            PaymentConfigErrorCode::WrongType, "$",
            std::string{"a payment config must be a JSON object, found "} + config.type_name());
    }
    for (const FieldSpec& spec : fields) {
        const json* value = find_field(config, spec.name);
        if (value == nullptr) {
            if (spec.required) {
                return config_error(PaymentConfigErrorCode::MissingField, spec.name,
                                    "required field is missing");
            }
            continue;
        }
        if (!is_kind(*value, spec.kind)) {
            return config_error(PaymentConfigErrorCode::WrongType, spec.name,
                                std::string{"expected "} + kind_description(spec.kind) +
                                    ", found " + value->type_name());
        }
        if (spec.kind == FieldKind::Integer || spec.kind == FieldKind::Amount) {
            if (beyond_int64(*value)) {
                return config_error(PaymentConfigErrorCode::InvalidValue, spec.name,
                                    "integer does not fit in 64 bits");
            }
            if (spec.kind == FieldKind::Amount && value->get<std::int64_t>() < 0) {
                return config_error(PaymentConfigErrorCode::NegativeAmount, spec.name,
                                    "an amount must not be negative");
            }
        }
    }
    for (const auto& item : config.items()) {
        const std::string& key = item.key();
        if (key == "type" || key == "currency") {
            continue;
        }
        const bool declared = std::any_of(fields.begin(), fields.end(),
                                          [&](const FieldSpec& spec) { return spec.name == key; });
        if (!declared) {
            return config_error(PaymentConfigErrorCode::UnknownField, key,
                                "this rule has no such field");
        }
    }
    return std::nullopt;
}

// ---- PaymentRule ---------------------------------------------------------------------------

std::optional<PaymentConfigError> PaymentRule::validate(const json& config) const noexcept {
    if (!config.is_object()) {
        return config_error(
            PaymentConfigErrorCode::WrongType, "$",
            std::string{"a payment config must be a JSON object, found "} + config.type_name());
    }

    const json* type = find_field(config, "type");
    if (type == nullptr) {
        return config_error(PaymentConfigErrorCode::MissingField, "type",
                            "required field is missing");
    }
    if (!type->is_string()) {
        return config_error(PaymentConfigErrorCode::WrongType, "type",
                            std::string{"expected a string, found "} + type->type_name());
    }
    if (type->get<std::string>() != type_) {
        return config_error(
            PaymentConfigErrorCode::UnknownType, "type",
            "this config is for rule type '" + type->get<std::string>() + "', not '" + type_ + "'");
    }

    const json* currency = find_field(config, "currency");
    if (currency == nullptr) {
        return config_error(PaymentConfigErrorCode::MissingField, "currency",
                            "required field is missing");
    }
    if (!currency->is_string()) {
        return config_error(PaymentConfigErrorCode::WrongType, "currency",
                            std::string{"expected a string, found "} + currency->type_name());
    }
    const Result<Currency> parsed = Currency::create(currency->get<std::string>());
    if (!parsed.ok()) {
        return config_error(PaymentConfigErrorCode::InvalidValue, "currency",
                            parsed.status().message());
    }

    return check_config(config);
}

Result<CostBreakdown> PaymentRule::cost(const PaymentConfig& config,
                                        const ActorWork& work) const noexcept {
    if (config.type() != type_) {
        return Status::error(
            StatusCode::InvalidArgument,
            "this config is for rule type '" + config.type() + "', not '" + type_ + "'",
            "payment rule: " + type_);
    }
    if (Status s = check_work(work); !s.ok()) {
        return s;
    }
    Result<CostBreakdown> priced = price(config, work);
    if (priced.ok() && priced.value().currency() != config.currency()) {
        return Status::error(StatusCode::Internal,
                             "a payment rule returned a breakdown in another currency",
                             "payment rule: " + type_);
    }
    return priced;
}

}  // namespace cuecut::engine
