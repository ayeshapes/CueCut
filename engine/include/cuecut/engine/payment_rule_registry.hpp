#pragma once

#include <cstddef>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/payment_rule.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// The payment rules that exist, keyed by type string, and the one place that turns a config
// into a priced actor. It is the evaluator for payment: it looks a rule up by the config's
// type and calls it, and it names no concrete rule, so adding a rule means writing the class
// and calling `add`; this file and everything that uses the registry stay as they are.
//
// Built once (rules registered), then shared read-only; `add` is not thread-safe.
class PaymentRuleRegistry {
public:
    // InvalidArgument for a null rule or one whose type is empty; AlreadyExists when the type is
    // taken. Either way the registry is unchanged.
    [[nodiscard]] Status add(std::unique_ptr<const PaymentRule> rule) noexcept;

    // The rule with this type, or nullptr. The type is matched exactly (case included).
    [[nodiscard]] const PaymentRule* find(std::string_view type) const noexcept;

    // Every registered type, sorted (byte order): deterministic whatever the order of `add`.
    [[nodiscard]] std::vector<std::string> types() const;
    [[nodiscard]] std::size_t size() const noexcept { return rules_.size(); }

    // Validates `config` against the schema of the rule it names and, if it passes, returns it
    // as a PaymentConfig. The first problem is the error, with its code and the field at fault:
    //
    //   WrongType       the config is not an object ("$"), or "type" or "currency" is not a string
    //   MissingField    "type" or "currency" absent, or a required field of the rule
    //   UnknownType     "type" names no registered rule
    //   InvalidValue    "currency" is not a supported ISO 4217 code, or an integer beyond int64
    //   NegativeAmount  an amount field below zero
    //   UnknownField    a field the rule does not declare
    //
    // The rule decides which fields it has and of what kind (`PaymentRule::validate`).
    [[nodiscard]] PaymentConfigResult load_config(const nlohmann::json& config) const noexcept;

    // Prices one actor's days: finds the rule for `config.type()` and calls `PaymentRule::cost`.
    // NotFound when no rule has that type (a config made by another registry); otherwise the
    // errors of `PaymentRule::cost`.
    [[nodiscard]] Result<CostBreakdown> cost(const PaymentConfig& config,
                                             const ActorWork& work) const noexcept;

private:
    // Sorted by type, so lookups are a binary search and `types()` needs no sort.
    std::vector<std::unique_ptr<const PaymentRule>> rules_;
};

}  // namespace cuecut::engine
