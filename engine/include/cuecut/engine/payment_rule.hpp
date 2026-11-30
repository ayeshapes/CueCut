#pragma once

#include <cstdint>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

// ---- Config errors -------------------------------------------------------------------------

// Why a payment rule config was refused. Each value is a distinct, stable code (docs/specs/
// payment-rules.md): never renumber, reuse or remove one; add new codes at the end.
//
// These are not StatusCodes. A StatusCode is mirrored in the API contract, so a code for one
// subsystem does not go there; `PaymentConfigError::to_status` maps every one of these to
// StatusCode::InvalidArgument for callers that only want a Status.
enum class PaymentConfigErrorCode : std::uint8_t {
    UnknownType = 1,     // "type" names no registered rule
    MissingField = 2,    // a required field is absent
    WrongType = 3,       // a field is present but is not the kind the rule declares
    NegativeAmount = 4,  // an amount field is below zero
    InvalidValue = 5,    // right kind, unusable value: a bad currency code, an integer beyond int64
    UnknownField = 6,    // a field the rule does not declare (loading is strict)
};

// Stable upper-snake name, e.g. "NEGATIVE_AMOUNT". "UNKNOWN" for a value outside the enum.
[[nodiscard]] std::string_view payment_config_error_name(PaymentConfigErrorCode code) noexcept;

// The first problem found in a config: what kind, in which field, in words.
struct PaymentConfigError {
    PaymentConfigErrorCode code;
    // The field at fault: a top-level key such as "day_rate", or "$" for the whole config.
    std::string field;
    // For a person; not stable. Branch on `code`.
    std::string message;

    // InvalidArgument, with the message and the context "payment config: <field>".
    [[nodiscard]] Status to_status() const noexcept;

    friend bool operator==(const PaymentConfigError&, const PaymentConfigError&) noexcept = default;
};

// ---- A validated config --------------------------------------------------------------------

// A payment rule config that passed validation: the rule type, the currency every amount in it
// is in, and the JSON itself. Only `PaymentRuleRegistry::load_config` makes one, so holding one
// means the rule it names accepted it. Cheap to copy (the JSON is shared and never changes).
//
// Money in a config is integer minor units in the config's one `currency`, so a rule cannot be
// given amounts in two currencies.
class PaymentConfig {
public:
    [[nodiscard]] const std::string& type() const noexcept { return type_; }
    [[nodiscard]] const Currency& currency() const noexcept { return currency_; }
    [[nodiscard]] const nlohmann::json& json() const noexcept { return *json_; }

    // Typed reads for rules, by top-level field name. Nothing when the field is absent or is
    // not of that kind (a validated config has the declared kinds, so for a declared field that
    // means absent).
    [[nodiscard]] std::optional<Money> amount(std::string_view field) const noexcept;
    [[nodiscard]] std::optional<std::int64_t> integer(std::string_view field) const noexcept;
    [[nodiscard]] std::optional<std::string> text(std::string_view field) const noexcept;
    [[nodiscard]] std::optional<bool> flag(std::string_view field) const noexcept;

private:
    friend class PaymentRuleRegistry;
    PaymentConfig(std::string type, Currency currency, std::shared_ptr<const nlohmann::json> json)
        : type_(std::move(type)), currency_(currency), json_(std::move(json)) {}

    std::string type_;
    Currency currency_;
    std::shared_ptr<const nlohmann::json> json_;
};

// A PaymentConfig or a PaymentConfigError, in the style of Result<T> but with the structured
// error. Calling value() on an error, or error() on a success, terminates; check ok() first.
class [[nodiscard]] PaymentConfigResult {
public:
    PaymentConfigResult(PaymentConfig config) : state_(std::move(config)) {}
    PaymentConfigResult(PaymentConfigError error) : state_(std::move(error)) {}

    [[nodiscard]] bool ok() const noexcept { return std::holds_alternative<PaymentConfig>(state_); }
    [[nodiscard]] const PaymentConfig& value() const& noexcept;
    [[nodiscard]] const PaymentConfigError& error() const& noexcept;
    // OK, or the error as an InvalidArgument Status.
    [[nodiscard]] Status status() const noexcept;

private:
    std::variant<PaymentConfig, PaymentConfigError> state_;
};

// ---- Declaring fields ----------------------------------------------------------------------

enum class FieldKind : std::uint8_t {
    String,   // a JSON string
    Integer,  // a JSON integer in int64; may be negative
    Boolean,  // true or false
    Amount,   // a JSON integer of minor units, >= 0, in the config's currency
};

struct FieldSpec {
    std::string name;
    FieldKind kind;
    bool required = true;
};

// Checks `config` (a JSON object) against `fields` and nothing else: the first problem, or
// nothing. For a rule's own `check_config`; the envelope fields `type` and `currency` are
// always allowed and are checked by PaymentRule::validate, so do not declare them.
//
// In order: for each declared field in the order given, MissingField if required and absent,
// WrongType if it is present but not of its kind (null, 5.0 for an integer, a number in a
// string: nothing is coerced), NegativeAmount for an Amount below zero, InvalidValue for an
// integer that does not fit in int64. Then UnknownField for the first undeclared key (by key
// order). A config that is not an object is WrongType for "$".
[[nodiscard]] std::optional<PaymentConfigError> check_fields(
    const nlohmann::json& config, std::span<const FieldSpec> fields) noexcept;

// ---- What a rule costs ---------------------------------------------------------------------

// The scenes an actor shoots on one worked day, as the time of day each one is scheduled for:
// the `[start_minute, end_minute)` of the scene's `Slot` in the schedule, in running order.
struct ActorDayScenes {
    DayIdx day;
    std::vector<Interval> scenes;
};

// The days one actor works and is held, as a rule sees them.
//
// Both lists are strictly increasing (sorted, no repeats) valid days and share no day. A day in
// neither is a day the actor is not paid for: before the first, after the last, or released.
// Pickup fees come from the drop-and-pickup costing (docs/specs/cost-model.md), not from here.
//
// `scene_times` says WHEN the actor works on a worked day, for the rules that pay by the hour.
// It is optional: a rule that pays by the day ignores it, and a rule that needs it refuses
// (InvalidArgument) a worked day that has no entry. When it is not empty it is checked for every
// rule: entries are strictly increasing by day, each day is in `days_worked`, each has at least
// one scene, and the scenes of a day are non-empty, in order and do not overlap (two that only
// touch are fine). Held days have no scenes.
//
// `contract_start` and `contract_stop` are the actor's contract window, as in `Actor`: both ends
// inclusive, and either may be absent to leave that side open (neither: no contract limit). When
// set they are valid days, and the stop is not before the start; that is checked for every rule.
// Only a rule whose terms depend on the contract uses them (the hold rule ignores a held day
// outside it). Pay rules do not police whether worked days are inside the contract: that is a hard
// constraint, checked by the validator.
struct ActorWork {
    std::string actor_id;  // not empty
    std::vector<DayIdx> days_worked;
    std::vector<DayIdx> days_held;
    std::vector<ActorDayScenes> scene_times;
    std::optional<DayIdx> contract_start = std::nullopt;
    std::optional<DayIdx> contract_stop = std::nullopt;
};

// How one kind of payment is configured and priced. A rule is pluggable: it is a class that
// states its type string, checks its own config fields and prices an actor's days, and it is
// added to a PaymentRuleRegistry. Nothing that evaluates payment names a concrete rule, so a new
// rule needs no change anywhere else.
//
// Like HardConstraint, the public methods are not virtual: they run the checks every rule needs
// before the rule's own, so a new rule cannot skip them. Rules are stateless and read-only and
// may be shared between threads.
class PaymentRule {
public:
    virtual ~PaymentRule() = default;
    PaymentRule(const PaymentRule&) = delete;
    PaymentRule& operator=(const PaymentRule&) = delete;

    // The value of "type" in a config for this rule, e.g. "daily". Not empty (the registry
    // refuses an empty one).
    [[nodiscard]] std::string_view type() const noexcept { return type_; }

    // Nothing when `config` is valid for this rule, else the first problem. Checks that it is a
    // JSON object, that "type" is this rule's type, that "currency" is a supported ISO 4217
    // code, and then the rule's own fields (`check_config`).
    [[nodiscard]] std::optional<PaymentConfigError> validate(
        const nlohmann::json& config) const noexcept;

    // Prices one actor's days under `config`: lines in the config's currency, with the actor's id
    // as the resource. InvalidArgument when the config is for another rule type or `work` breaks
    // the rules of ActorWork; Internal when the rule returned a breakdown in another currency.
    // Otherwise whatever the rule reports.
    [[nodiscard]] Result<CostBreakdown> cost(const PaymentConfig& config,
                                             const ActorWork& work) const noexcept;

protected:
    explicit PaymentRule(std::string type) : type_(std::move(type)) {}

private:
    // The rule's own fields; the envelope is already checked. Usually `check_fields`.
    [[nodiscard]] virtual std::optional<PaymentConfigError> check_config(
        const nlohmann::json& config) const noexcept = 0;

    // Called only with a config that is valid for this rule and a valid `work`.
    [[nodiscard]] virtual Result<CostBreakdown> price(const PaymentConfig& config,
                                                      const ActorWork& work) const noexcept = 0;

    std::string type_;
};

}  // namespace cuecut::engine
