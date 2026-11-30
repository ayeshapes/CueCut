#include "cuecut/engine/payment_rule_registry.hpp"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <utility>

namespace cuecut::engine {

namespace {

using json = nlohmann::json;

}  // namespace

Status PaymentRuleRegistry::add(std::unique_ptr<const PaymentRule> rule) noexcept {
    if (rule == nullptr) {
        return Status::error(StatusCode::InvalidArgument, "a payment rule must not be null",
                             "payment rule registry");
    }
    const std::string_view type = rule->type();
    if (type.empty()) {
        return Status::error(StatusCode::InvalidArgument, "a payment rule needs a non-empty type",
                             "payment rule registry");
    }
    const auto position =
        std::lower_bound(rules_.begin(), rules_.end(), type,
                         [](const std::unique_ptr<const PaymentRule>& existing,
                            std::string_view wanted) { return existing->type() < wanted; });
    if (position != rules_.end() && (*position)->type() == type) {
        return Status::error(StatusCode::AlreadyExists,
                             "a payment rule with this type is already registered",
                             "payment rule registry: type=" + std::string{type});
    }
    rules_.insert(position, std::move(rule));
    return Status{};
}

const PaymentRule* PaymentRuleRegistry::find(std::string_view type) const noexcept {
    const auto position =
        std::lower_bound(rules_.begin(), rules_.end(), type,
                         [](const std::unique_ptr<const PaymentRule>& existing,
                            std::string_view wanted) { return existing->type() < wanted; });
    if (position == rules_.end() || (*position)->type() != type) {
        return nullptr;
    }
    return position->get();
}

std::vector<std::string> PaymentRuleRegistry::types() const {
    std::vector<std::string> types;
    types.reserve(rules_.size());
    for (const auto& rule : rules_) {
        types.emplace_back(rule->type());
    }
    return types;
}

PaymentConfigResult PaymentRuleRegistry::load_config(const json& config) const noexcept {
    if (!config.is_object()) {
        return PaymentConfigError{
            PaymentConfigErrorCode::WrongType, "$",
            std::string{"a payment config must be a JSON object, found "} + config.type_name()};
    }
    const auto type = config.find("type");
    if (type == config.end()) {
        return PaymentConfigError{PaymentConfigErrorCode::MissingField, "type",
                                  "required field is missing"};
    }
    if (!type->is_string()) {
        return PaymentConfigError{PaymentConfigErrorCode::WrongType, "type",
                                  std::string{"expected a string, found "} + type->type_name()};
    }
    const std::string type_name = type->get<std::string>();
    const PaymentRule* rule = find(type_name);
    if (rule == nullptr) {
        std::string known;
        for (const std::string& name : types()) {
            known += known.empty() ? "'" : ", '";
            known += name + "'";
        }
        return PaymentConfigError{PaymentConfigErrorCode::UnknownType, "type",
                                  "no payment rule has type '" + type_name + "'; registered: " +
                                      (known.empty() ? std::string{"none"} : known)};
    }
    if (std::optional<PaymentConfigError> error = rule->validate(config); error.has_value()) {
        return *std::move(error);
    }
    // validate() has checked that "currency" is a string holding a supported code.
    const Result<Currency> currency = Currency::create(config.find("currency")->get<std::string>());
    if (!currency.ok()) {
        return PaymentConfigError{PaymentConfigErrorCode::InvalidValue, "currency",
                                  currency.status().message()};
    }
    return PaymentConfig{type_name, currency.value(), std::make_shared<const json>(config)};
}

Result<CostBreakdown> PaymentRuleRegistry::cost(const PaymentConfig& config,
                                                const ActorWork& work) const noexcept {
    const PaymentRule* rule = find(config.type());
    if (rule == nullptr) {
        return Status::error(StatusCode::NotFound,
                             "no payment rule is registered for this config's type",
                             "payment rule registry: type=" + config.type());
    }
    return rule->cost(config, work);
}

}  // namespace cuecut::engine
