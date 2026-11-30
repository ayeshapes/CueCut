#include "cuecut/engine/payment_rule.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/payment_rule_registry.hpp"

using cuecut::engine::ActorWork;
using cuecut::engine::CostBreakdown;
using cuecut::engine::CostComponent;
using cuecut::engine::CostLineSpec;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::FieldKind;
using cuecut::engine::FieldSpec;
using cuecut::engine::Money;
using cuecut::engine::multiply;
using cuecut::engine::PaymentConfig;
using cuecut::engine::PaymentConfigError;
using cuecut::engine::PaymentConfigErrorCode;
using cuecut::engine::PaymentConfigResult;
using cuecut::engine::PaymentRule;
using cuecut::engine::PaymentRuleRegistry;
using cuecut::engine::Result;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;

using Json = nlohmann::json;
using Code = PaymentConfigErrorCode;

namespace {

constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

// ---- Rules that exist only in these tests --------------------------------------------------
//
// None of them is a payment rule CueCut ships. They show that a rule is a class in a test file
// and a call to `add`: the registry, the config loader and the evaluator know none of them.

// The runs of consecutive days in a strictly increasing list, as half-open ranges.
std::vector<DayRange> runs_of(const std::vector<DayIdx>& days) {
    std::vector<DayRange> runs;
    std::size_t i = 0;
    while (i < days.size()) {
        std::size_t j = i + 1;
        while (j < days.size() && days[j].value() == days[j - 1].value() + 1) {
            ++j;
        }
        runs.push_back(DayRange::create(days[i], DayIdx{days[j - 1].value() + 1}).value());
        i = j;
    }
    return runs;
}

// "test_flat": a flat rate per worked day and an optional one per held day. One line per run of
// consecutive days.
class TestFlatRule final : public PaymentRule {
public:
    TestFlatRule() : PaymentRule("test_flat") {}

private:
    std::optional<PaymentConfigError> check_config(const Json& config) const noexcept override {
        const std::vector<FieldSpec> fields{
            {"day_rate", FieldKind::Amount, true},      {"hold_rate", FieldKind::Amount, false},
            {"label", FieldKind::String, false},        {"strict", FieldKind::Boolean, false},
            {"shift_hours", FieldKind::Integer, false},
        };
        return cuecut::engine::check_fields(config, fields);
    }

    Result<CostBreakdown> price(const PaymentConfig& config,
                                const ActorWork& work) const noexcept override {
        CostBreakdown breakdown{config.currency()};
        const Money day_rate = config.amount("day_rate").value();
        const Money hold_rate = config.amount("hold_rate").value_or(Money::zero(config.currency()));

        for (const DayRange& run : runs_of(work.days_worked)) {
            const Result<Money> amount = multiply(day_rate, run.length());
            if (!amount.ok()) {
                return amount.status();
            }
            if (Status s = breakdown.add_line(CostLineSpec{
                    CostComponent::ActorWorking, work.actor_id, run, amount.value(), "worked"});
                !s.ok()) {
                return s;
            }
        }
        for (const DayRange& run : runs_of(work.days_held)) {
            const Result<Money> amount = multiply(hold_rate, run.length());
            if (!amount.ok()) {
                return amount.status();
            }
            if (hold_rate.minor_units() == 0) {
                continue;
            }
            if (Status s = breakdown.add_line(CostLineSpec{CostComponent::ActorHold, work.actor_id,
                                                           run, amount.value(), "held"});
                !s.ok()) {
                return s;
            }
        }
        return breakdown;
    }
};

// "test_free": no fields, costs nothing.
class TestFreeRule final : public PaymentRule {
public:
    TestFreeRule() : PaymentRule("test_free") {}

private:
    std::optional<PaymentConfigError> check_config(const Json& config) const noexcept override {
        return cuecut::engine::check_fields(config, {});
    }
    Result<CostBreakdown> price(const PaymentConfig& config,
                                const ActorWork&) const noexcept override {
        return CostBreakdown{config.currency()};
    }
};

// "test_double": twice the day rate for the whole run of days worked, one line.
class TestDoubleRule final : public PaymentRule {
public:
    TestDoubleRule() : PaymentRule("test_double") {}

private:
    std::optional<PaymentConfigError> check_config(const Json& config) const noexcept override {
        const std::vector<FieldSpec> fields{{"day_rate", FieldKind::Amount, true}};
        return cuecut::engine::check_fields(config, fields);
    }
    Result<CostBreakdown> price(const PaymentConfig& config,
                                const ActorWork& work) const noexcept override {
        CostBreakdown breakdown{config.currency()};
        for (const DayRange& run : runs_of(work.days_worked)) {
            const Result<Money> amount =
                multiply(config.amount("day_rate").value(), 2 * run.length());
            if (!amount.ok()) {
                return amount.status();
            }
            if (Status s =
                    breakdown.add_line(CostLineSpec{CostComponent::ActorWorking, work.actor_id, run,
                                                    amount.value(), "double time"});
                !s.ok()) {
                return s;
            }
        }
        return breakdown;
    }
};

// "test_bad_currency": a broken rule that answers in euros whatever the config says.
class TestBadCurrencyRule final : public PaymentRule {
public:
    TestBadCurrencyRule() : PaymentRule("test_bad_currency") {}

private:
    std::optional<PaymentConfigError> check_config(const Json& config) const noexcept override {
        return cuecut::engine::check_fields(config, {});
    }
    Result<CostBreakdown> price(const PaymentConfig&, const ActorWork&) const noexcept override {
        return CostBreakdown{Currency::create("EUR").value()};
    }
};

// ---- Helpers -------------------------------------------------------------------------------

PaymentRuleRegistry make_registry() {
    PaymentRuleRegistry registry;
    EXPECT_TRUE(registry.add(std::make_unique<TestFlatRule>()).ok());
    EXPECT_TRUE(registry.add(std::make_unique<TestFreeRule>()).ok());
    return registry;
}

Json parse(const char* text) { return Json::parse(text); }

// Loading `text` must fail with exactly this code, in exactly this field.
void expect_error(const PaymentRuleRegistry& registry, const char* text, Code code,
                  const char* field) {
    const PaymentConfigResult result = registry.load_config(parse(text));
    ASSERT_FALSE(result.ok()) << text;
    EXPECT_EQ(result.error().code, code) << text << "\n  " << result.error().message;
    EXPECT_EQ(result.error().field, field) << text;
    EXPECT_FALSE(result.error().message.empty()) << text;
}

PaymentConfig load(const PaymentRuleRegistry& registry, const char* text) {
    const PaymentConfigResult result = registry.load_config(parse(text));
    EXPECT_TRUE(result.ok()) << text << "\n  " << (result.ok() ? "" : result.error().message);
    return result.value();
}

std::vector<DayIdx> days_of(std::initializer_list<int> values) {
    std::vector<DayIdx> days;
    for (const int value : values) {
        days.push_back(DayIdx{value});
    }
    return days;
}

ActorWork work(std::initializer_list<int> worked, std::initializer_list<int> held) {
    return ActorWork{"sam", days_of(worked), days_of(held), {}};
}

constexpr const char* kFlatUsd = R"({"type":"test_flat","currency":"USD","day_rate":50000})";

}  // namespace

// ---- Registry ------------------------------------------------------------------------------

TEST(PaymentRuleRegistry, FindsARegisteredRuleByItsType) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentRule* flat = registry.find("test_flat");
    ASSERT_NE(flat, nullptr);
    EXPECT_EQ(flat->type(), "test_flat");
    const PaymentRule* free = registry.find("test_free");
    ASSERT_NE(free, nullptr);
    EXPECT_EQ(free->type(), "test_free");
    EXPECT_NE(flat, free);
    EXPECT_EQ(registry.size(), 2U);
}

TEST(PaymentRuleRegistry, ReturnsNothingForAnUnknownEmptyOrDifferentlyCasedType) {
    const PaymentRuleRegistry registry = make_registry();
    EXPECT_EQ(registry.find("nope"), nullptr);
    EXPECT_EQ(registry.find(""), nullptr);
    EXPECT_EQ(registry.find("TEST_FLAT"), nullptr);
    EXPECT_EQ(registry.find("test_fla"), nullptr);
    EXPECT_EQ(registry.find("test_flat "), nullptr);
}

TEST(PaymentRuleRegistry, StartsEmpty) {
    const PaymentRuleRegistry registry;
    EXPECT_EQ(registry.size(), 0U);
    EXPECT_TRUE(registry.types().empty());
    EXPECT_EQ(registry.find("test_flat"), nullptr);
}

TEST(PaymentRuleRegistry, ListsTypesSortedWhateverTheOrderOfRegistration) {
    PaymentRuleRegistry forward;
    ASSERT_TRUE(forward.add(std::make_unique<TestBadCurrencyRule>()).ok());
    ASSERT_TRUE(forward.add(std::make_unique<TestDoubleRule>()).ok());
    ASSERT_TRUE(forward.add(std::make_unique<TestFlatRule>()).ok());
    PaymentRuleRegistry backward;
    ASSERT_TRUE(backward.add(std::make_unique<TestFlatRule>()).ok());
    ASSERT_TRUE(backward.add(std::make_unique<TestDoubleRule>()).ok());
    ASSERT_TRUE(backward.add(std::make_unique<TestBadCurrencyRule>()).ok());

    const std::vector<std::string> expected{"test_bad_currency", "test_double", "test_flat"};
    EXPECT_EQ(forward.types(), expected);
    EXPECT_EQ(backward.types(), expected);
    EXPECT_NE(backward.find("test_double"), nullptr);
}

TEST(PaymentRuleRegistry, RejectsADuplicateTypeAndKeepsTheFirstRule) {
    PaymentRuleRegistry registry;
    auto first = std::make_unique<TestFlatRule>();
    const PaymentRule* first_address = first.get();
    ASSERT_TRUE(registry.add(std::move(first)).ok());

    const Status duplicate = registry.add(std::make_unique<TestFlatRule>());
    EXPECT_EQ(duplicate.code(), StatusCode::AlreadyExists);
    EXPECT_EQ(registry.size(), 1U);
    EXPECT_EQ(registry.find("test_flat"), first_address);
}

TEST(PaymentRuleRegistry, RejectsANullRuleAndARuleWithAnEmptyType) {
    class EmptyTypeRule final : public PaymentRule {
    public:
        EmptyTypeRule() : PaymentRule("") {}

    private:
        std::optional<PaymentConfigError> check_config(const Json&) const noexcept override {
            return std::nullopt;
        }
        Result<CostBreakdown> price(const PaymentConfig& config,
                                    const ActorWork&) const noexcept override {
            return CostBreakdown{config.currency()};
        }
    };

    PaymentRuleRegistry registry;
    EXPECT_EQ(registry.add(nullptr).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(registry.add(std::make_unique<EmptyTypeRule>()).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(registry.size(), 0U);
}

// ---- Config errors: each has its own code and names the field ------------------------------

TEST(PaymentConfigErrors, UnknownTypeNamesTheTypeField) {
    const PaymentRuleRegistry registry = make_registry();
    expect_error(registry, R"({"type":"nope","currency":"USD"})", Code::UnknownType, "type");
}

TEST(PaymentConfigErrors, UnknownTypeListsWhatIsRegistered) {
    const PaymentConfigResult result =
        make_registry().load_config(parse(R"({"type":"nope","currency":"USD"})"));
    ASSERT_FALSE(result.ok());
    EXPECT_NE(result.error().message.find("nope"), std::string::npos);
    EXPECT_NE(result.error().message.find("test_flat"), std::string::npos);
    EXPECT_NE(result.error().message.find("test_free"), std::string::npos);
}

TEST(PaymentConfigErrors, AnythingIsUnknownToAnEmptyRegistry) {
    const PaymentRuleRegistry empty;
    expect_error(empty, kFlatUsd, Code::UnknownType, "type");
}

TEST(PaymentConfigErrors, TypeIsMatchedExactly) {
    const PaymentRuleRegistry registry = make_registry();
    expect_error(registry, R"({"type":"TEST_FLAT","currency":"USD","day_rate":1})",
                 Code::UnknownType, "type");
    expect_error(registry, R"({"type":"","currency":"USD"})", Code::UnknownType, "type");
}

TEST(PaymentConfigErrors, MissingTypeIsAMissingField) {
    expect_error(make_registry(), R"({"currency":"USD","day_rate":1})", Code::MissingField, "type");
}

TEST(PaymentConfigErrors, TypeThatIsNotAStringIsWrongType) {
    const PaymentRuleRegistry registry = make_registry();
    expect_error(registry, R"({"type":5,"currency":"USD"})", Code::WrongType, "type");
    expect_error(registry, R"({"type":null,"currency":"USD"})", Code::WrongType, "type");
    expect_error(registry, R"({"type":["test_flat"],"currency":"USD"})", Code::WrongType, "type");
}

TEST(PaymentConfigErrors, AConfigThatIsNotAnObjectIsWrongTypeForTheWholeConfig) {
    const PaymentRuleRegistry registry = make_registry();
    expect_error(registry, "[]", Code::WrongType, "$");
    expect_error(registry, "null", Code::WrongType, "$");
    expect_error(registry, "\"test_flat\"", Code::WrongType, "$");
    expect_error(registry, "5", Code::WrongType, "$");
}

TEST(PaymentConfigErrors, MissingCurrencyIsAMissingField) {
    expect_error(make_registry(), R"({"type":"test_flat","day_rate":1})", Code::MissingField,
                 "currency");
}

TEST(PaymentConfigErrors, CurrencyThatIsNotAStringIsWrongType) {
    expect_error(make_registry(), R"({"type":"test_flat","currency":840,"day_rate":1})",
                 Code::WrongType, "currency");
}

TEST(PaymentConfigErrors, CurrencyThatIsNotASupportedCodeIsAnInvalidValue) {
    const PaymentRuleRegistry registry = make_registry();
    for (const char* bad : {"usd", "US", "USDD", "XXX", "CLF", ""}) {
        const std::string text =
            std::string{R"({"type":"test_flat","day_rate":1,"currency":")"} + bad + "\"}";
        expect_error(registry, text.c_str(), Code::InvalidValue, "currency");
    }
}

TEST(PaymentConfigErrors, MissingRequiredFieldNamesIt) {
    expect_error(make_registry(), R"({"type":"test_flat","currency":"USD"})", Code::MissingField,
                 "day_rate");
}

TEST(PaymentConfigErrors, WrongTypeNamesTheField) {
    const PaymentRuleRegistry registry = make_registry();
    const std::string head = R"({"type":"test_flat","currency":"USD",)";
    for (const char* bad :
         {R"("day_rate":"500")", R"("day_rate":500.5)", R"("day_rate":500.0)", R"("day_rate":true)",
          R"("day_rate":null)", R"("day_rate":[500])", R"("day_rate":{"amount":500})"}) {
        const std::string text = head + bad + "}";
        expect_error(registry, text.c_str(), Code::WrongType, "day_rate");
    }
}

TEST(PaymentConfigErrors, WrongTypeIsCheckedForEveryKindOfField) {
    const PaymentRuleRegistry registry = make_registry();
    const std::string head = R"({"type":"test_flat","currency":"USD","day_rate":1,)";
    expect_error(registry, (head + R"("hold_rate":"20")" + "}").c_str(), Code::WrongType,
                 "hold_rate");
    expect_error(registry, (head + R"("label":7)" + "}").c_str(), Code::WrongType, "label");
    expect_error(registry, (head + R"("strict":"yes")" + "}").c_str(), Code::WrongType, "strict");
    expect_error(registry, (head + R"("strict":1)" + "}").c_str(), Code::WrongType, "strict");
    expect_error(registry, (head + R"("shift_hours":1.5)" + "}").c_str(), Code::WrongType,
                 "shift_hours");
    // An optional field that is present but null is the wrong type, not "absent".
    expect_error(registry, (head + R"("label":null)" + "}").c_str(), Code::WrongType, "label");
}

TEST(PaymentConfigErrors, NegativeAmountNamesTheField) {
    const PaymentRuleRegistry registry = make_registry();
    expect_error(registry, R"({"type":"test_flat","currency":"USD","day_rate":-1})",
                 Code::NegativeAmount, "day_rate");
    expect_error(registry,
                 R"({"type":"test_flat","currency":"USD","day_rate":100,"hold_rate":-500})",
                 Code::NegativeAmount, "hold_rate");
    expect_error(registry,
                 R"({"type":"test_flat","currency":"USD","day_rate":-9223372036854775808})",
                 Code::NegativeAmount, "day_rate");
}

TEST(PaymentConfigErrors, ZeroAndTheLargestAmountAreNotNegative) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfig zero =
        load(registry, R"({"type":"test_flat","currency":"USD","day_rate":0})");
    EXPECT_EQ(zero.amount("day_rate").value(), Money::zero(Currency::create("USD").value()));
    const PaymentConfig big =
        load(registry, R"({"type":"test_flat","currency":"USD","day_rate":9223372036854775807})");
    EXPECT_EQ(big.amount("day_rate").value().minor_units(), kMax);
}

TEST(PaymentConfigErrors, ANegativeIntegerIsFineWhereTheFieldIsNotAnAmount) {
    const PaymentConfig config = load(
        make_registry(), R"({"type":"test_flat","currency":"USD","day_rate":1,"shift_hours":-3})");
    EXPECT_EQ(config.integer("shift_hours"), -3);
}

TEST(PaymentConfigErrors, AnIntegerBeyondInt64IsAnInvalidValue) {
    const PaymentRuleRegistry registry = make_registry();
    expect_error(registry,
                 R"({"type":"test_flat","currency":"USD","day_rate":18446744073709551615})",
                 Code::InvalidValue, "day_rate");
    expect_error(
        registry,
        R"({"type":"test_flat","currency":"USD","day_rate":1,"shift_hours":9223372036854775808})",
        Code::InvalidValue, "shift_hours");
}

TEST(PaymentConfigErrors, UnknownFieldNamesIt) {
    const PaymentRuleRegistry registry = make_registry();
    expect_error(registry, R"({"type":"test_flat","currency":"USD","day_rate":1,"bonus":5})",
                 Code::UnknownField, "bonus");
    // A rule with no fields of its own rejects any.
    expect_error(registry, R"({"type":"test_free","currency":"USD","day_rate":1})",
                 Code::UnknownField, "day_rate");
}

TEST(PaymentConfigErrors, TheFirstProblemInDeclarationOrderIsTheOneReported) {
    const PaymentRuleRegistry registry = make_registry();
    // day_rate is missing AND hold_rate is negative AND there is an unknown field.
    expect_error(registry, R"({"type":"test_flat","currency":"USD","hold_rate":-1,"bonus":1})",
                 Code::MissingField, "day_rate");
    // day_rate is fine; hold_rate is negative AND there is an unknown field.
    expect_error(registry,
                 R"({"type":"test_flat","currency":"USD","day_rate":1,"hold_rate":-1,"bonus":1})",
                 Code::NegativeAmount, "hold_rate");
}

TEST(PaymentConfigErrors, EnvelopeProblemsComeBeforeRuleFields) {
    // The currency is wrong and day_rate is missing: the currency is reported.
    expect_error(make_registry(), R"({"type":"test_flat","currency":"usd"})", Code::InvalidValue,
                 "currency");
}

TEST(PaymentConfigErrors, EveryCodeIsDistinctAndStable) {
    const std::vector<Code> all{Code::UnknownType,    Code::MissingField, Code::WrongType,
                                Code::NegativeAmount, Code::InvalidValue, Code::UnknownField};
    EXPECT_EQ(static_cast<int>(Code::UnknownType), 1);
    EXPECT_EQ(static_cast<int>(Code::MissingField), 2);
    EXPECT_EQ(static_cast<int>(Code::WrongType), 3);
    EXPECT_EQ(static_cast<int>(Code::NegativeAmount), 4);
    EXPECT_EQ(static_cast<int>(Code::InvalidValue), 5);
    EXPECT_EQ(static_cast<int>(Code::UnknownField), 6);
    for (std::size_t i = 0; i < all.size(); ++i) {
        for (std::size_t j = i + 1; j < all.size(); ++j) {
            EXPECT_NE(all[i], all[j]);
            EXPECT_NE(cuecut::engine::payment_config_error_name(all[i]),
                      cuecut::engine::payment_config_error_name(all[j]));
        }
    }
    EXPECT_EQ(cuecut::engine::payment_config_error_name(Code::UnknownType), "UNKNOWN_RULE_TYPE");
    EXPECT_EQ(cuecut::engine::payment_config_error_name(Code::MissingField), "MISSING_FIELD");
    EXPECT_EQ(cuecut::engine::payment_config_error_name(Code::WrongType), "WRONG_TYPE");
    EXPECT_EQ(cuecut::engine::payment_config_error_name(Code::NegativeAmount), "NEGATIVE_AMOUNT");
    EXPECT_EQ(cuecut::engine::payment_config_error_name(Code::InvalidValue), "INVALID_VALUE");
    EXPECT_EQ(cuecut::engine::payment_config_error_name(Code::UnknownField), "UNKNOWN_FIELD");
    EXPECT_EQ(cuecut::engine::payment_config_error_name(static_cast<Code>(99)), "UNKNOWN");
}

TEST(PaymentConfigErrors, EveryErrorBecomesAnInvalidArgumentStatusNamingTheField) {
    const PaymentConfigResult result = make_registry().load_config(
        parse(R"({"type":"test_flat","currency":"USD","day_rate":-1})"));
    ASSERT_FALSE(result.ok());
    const Status status = result.status();
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_NE(status.context().value_or("").find("day_rate"), std::string::npos);
    EXPECT_EQ(result.error().to_status().code(), StatusCode::InvalidArgument);

    EXPECT_TRUE(make_registry().load_config(parse(kFlatUsd)).status().ok());
}

// ---- A valid config ------------------------------------------------------------------------

TEST(PaymentConfigLoading, LoadsAValidConfigAndReadsItsFields) {
    const PaymentConfig config =
        load(make_registry(),
             R"({"type":"test_flat","currency":"JPY","day_rate":15000,"hold_rate":5000,
            "label":"Principal","strict":true,"shift_hours":10})");
    EXPECT_EQ(config.type(), "test_flat");
    EXPECT_EQ(config.currency(), Currency::create("JPY").value());
    EXPECT_EQ(config.amount("day_rate"), (Money{15000, Currency::create("JPY").value()}));
    EXPECT_EQ(config.amount("hold_rate"), (Money{5000, Currency::create("JPY").value()}));
    EXPECT_EQ(config.text("label"), "Principal");
    EXPECT_EQ(config.flag("strict"), true);
    EXPECT_EQ(config.integer("shift_hours"), 10);
    EXPECT_EQ(config.json()["day_rate"], 15000);
}

TEST(PaymentConfigLoading, OptionalFieldsMayBeAbsent) {
    const PaymentConfig config = load(make_registry(), kFlatUsd);
    EXPECT_FALSE(config.amount("hold_rate").has_value());
    EXPECT_FALSE(config.text("label").has_value());
    EXPECT_FALSE(config.flag("strict").has_value());
    EXPECT_FALSE(config.integer("shift_hours").has_value());
    EXPECT_FALSE(config.amount("not_a_field").has_value());
}

TEST(PaymentConfigLoading, TypedReadsRefuseTheWrongKind) {
    const PaymentConfig config =
        load(make_registry(), R"({"type":"test_flat","currency":"USD","day_rate":1,"label":"x"})");
    EXPECT_FALSE(config.amount("label").has_value());
    EXPECT_FALSE(config.integer("label").has_value());
    EXPECT_FALSE(config.text("day_rate").has_value());
    EXPECT_FALSE(config.flag("day_rate").has_value());
}

TEST(PaymentConfigLoading, ARuleWithNoFieldsLoadsFromJustTypeAndCurrency) {
    const PaymentConfig config = load(make_registry(), R"({"type":"test_free","currency":"EUR"})");
    EXPECT_EQ(config.type(), "test_free");
}

TEST(PaymentConfigLoading, TheRuleCanBeValidatedOnItsOwn) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentRule* flat = registry.find("test_flat");
    ASSERT_NE(flat, nullptr);
    EXPECT_FALSE(flat->validate(parse(kFlatUsd)).has_value());

    // A config for another rule is not valid for this one.
    const std::optional<PaymentConfigError> other =
        flat->validate(parse(R"({"type":"test_free","currency":"USD"})"));
    ASSERT_TRUE(other.has_value());
    EXPECT_EQ(other->code, Code::UnknownType);
    EXPECT_EQ(other->field, "type");

    const std::optional<PaymentConfigError> negative =
        flat->validate(parse(R"({"type":"test_flat","currency":"USD","day_rate":-5})"));
    ASSERT_TRUE(negative.has_value());
    EXPECT_EQ(negative->code, Code::NegativeAmount);
}

TEST(PaymentConfigLoading, CheckFieldsRefusesAConfigThatIsNotAnObject) {
    const std::optional<PaymentConfigError> error = cuecut::engine::check_fields(parse("[1]"), {});
    ASSERT_TRUE(error.has_value());
    EXPECT_EQ(error->code, Code::WrongType);
    EXPECT_EQ(error->field, "$");
}

// ---- Costing -------------------------------------------------------------------------------

TEST(PaymentRuleCost, PricesWorkedAndHeldDaysAsLinesForTheActor) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfig config = load(
        registry, R"({"type":"test_flat","currency":"USD","day_rate":50000,"hold_rate":20000})");

    // Worked 0-2 and 5, held 3-4.
    const Result<CostBreakdown> priced = registry.cost(config, work({0, 1, 2, 5}, {3, 4}));
    ASSERT_TRUE(priced.ok()) << priced.status().to_string();
    const CostBreakdown& breakdown = priced.value();

    ASSERT_EQ(breakdown.lines().size(), 3U);
    EXPECT_EQ(breakdown.lines()[0].component(), CostComponent::ActorWorking);
    EXPECT_EQ(breakdown.lines()[0].days(), DayRange::create(DayIdx{0}, DayIdx{3}).value());
    EXPECT_EQ(breakdown.lines()[0].amount().minor_units(), 150000);
    EXPECT_EQ(breakdown.lines()[0].resource_id(), "sam");
    EXPECT_EQ(breakdown.lines()[1].days(), DayRange::create(DayIdx{5}, DayIdx{6}).value());
    EXPECT_EQ(breakdown.lines()[1].amount().minor_units(), 50000);
    EXPECT_EQ(breakdown.lines()[2].component(), CostComponent::ActorHold);
    EXPECT_EQ(breakdown.lines()[2].days(), DayRange::create(DayIdx{3}, DayIdx{5}).value());
    EXPECT_EQ(breakdown.lines()[2].amount().minor_units(), 40000);

    EXPECT_EQ(breakdown.total().value().minor_units(), 240000);
    EXPECT_EQ(breakdown.total_for(CostComponent::ActorWorking).value().minor_units(), 200000);
    EXPECT_EQ(breakdown.total_for(CostComponent::ActorHold).value().minor_units(), 40000);
    EXPECT_EQ(breakdown.total_for_resource("sam").value().minor_units(), 240000);
}

TEST(PaymentRuleCost, UsesTheCurrencyOfTheConfig) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfig config =
        load(registry, R"({"type":"test_flat","currency":"JPY","day_rate":15000})");
    const CostBreakdown breakdown = registry.cost(config, work({0, 1}, {})).value();
    EXPECT_EQ(breakdown.currency(), Currency::create("JPY").value());
    EXPECT_EQ(breakdown.total().value(), (Money{30000, Currency::create("JPY").value()}));
}

TEST(PaymentRuleCost, NoDaysCostNothing) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfig config = load(registry, kFlatUsd);
    const CostBreakdown breakdown = registry.cost(config, work({}, {})).value();
    EXPECT_TRUE(breakdown.empty());
    EXPECT_EQ(breakdown.total().value().minor_units(), 0);
}

TEST(PaymentRuleCost, AnOverflowInTheRuleIsReportedNotWrapped) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfig config =
        load(registry, R"({"type":"test_flat","currency":"USD","day_rate":9223372036854775807})");
    EXPECT_EQ(registry.cost(config, work({0, 1}, {})).status().code(), StatusCode::InvalidArgument);
    // One day is exactly the maximum and is fine.
    EXPECT_TRUE(registry.cost(config, work({0}, {})).ok());
}

TEST(PaymentRuleCost, RefusesWorkThatBreaksTheRules) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfig config = load(registry, kFlatUsd);
    const auto code_of = [&](const ActorWork& w) {
        return registry.cost(config, w).status().code();
    };

    EXPECT_EQ(code_of(ActorWork{"", days_of({0}), {}, {}}), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(work({2, 1}, {})), StatusCode::InvalidArgument);      // not increasing
    EXPECT_EQ(code_of(work({1, 1}, {})), StatusCode::InvalidArgument);      // repeated
    EXPECT_EQ(code_of(work({}, {4, 3})), StatusCode::InvalidArgument);      // held not increasing
    EXPECT_EQ(code_of(work({0, 1, 2}, {1})), StatusCode::InvalidArgument);  // worked and held
    EXPECT_EQ(code_of(ActorWork{"sam", {DayIdx{}}, {}, {}}),
              StatusCode::InvalidArgument);  // invalid
    EXPECT_EQ(code_of(ActorWork{"sam", {}, {DayIdx{-4}}, {}}), StatusCode::InvalidArgument);
}

TEST(PaymentRuleCost, AcceptsWorkedAndHeldDaysThatInterleave) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfig config =
        load(registry, R"({"type":"test_flat","currency":"USD","day_rate":10,"hold_rate":3})");
    const CostBreakdown breakdown = registry.cost(config, work({0, 2, 4}, {1, 3})).value();
    EXPECT_EQ(breakdown.total().value().minor_units(), 30 + 6);
}

TEST(PaymentRuleCost, ARuleRefusesAConfigForAnotherType) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfig free = load(registry, R"({"type":"test_free","currency":"USD"})");
    EXPECT_EQ(registry.find("test_flat")->cost(free, work({0}, {})).status().code(),
              StatusCode::InvalidArgument);
}

TEST(PaymentRuleCost, ARegistryWithoutTheRuleCannotCostItsConfig) {
    const PaymentConfig config = load(make_registry(), kFlatUsd);
    const PaymentRuleRegistry empty;
    EXPECT_EQ(empty.cost(config, work({0}, {})).status().code(), StatusCode::NotFound);
}

TEST(PaymentRuleCost, ABreakdownInAnotherCurrencyFromARuleIsAnInternalError) {
    PaymentRuleRegistry registry;
    ASSERT_TRUE(registry.add(std::make_unique<TestBadCurrencyRule>()).ok());
    const PaymentConfig config = load(registry, R"({"type":"test_bad_currency","currency":"USD"})");
    EXPECT_EQ(registry.cost(config, work({0}, {})).status().code(), StatusCode::Internal);
}

TEST(PaymentRuleCost, EachConfigIsCostedByTheRuleItNames) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfig flat = load(registry, kFlatUsd);
    const PaymentConfig free = load(registry, R"({"type":"test_free","currency":"USD"})");
    EXPECT_EQ(registry.cost(flat, work({0}, {})).value().total().value().minor_units(), 50000);
    EXPECT_EQ(registry.cost(free, work({0}, {})).value().total().value().minor_units(), 0);
}

TEST(PaymentRuleCost, AddingARuleNeedsNoChangeToTheEvaluator) {
    // The evaluator is PaymentRuleRegistry::cost. A rule defined in this test file is added after
    // the registry has been in use, and is loaded and costed through the same calls.
    PaymentRuleRegistry registry = make_registry();
    const PaymentConfig flat = load(registry, kFlatUsd);
    EXPECT_EQ(registry.load_config(parse(R"({"type":"test_double","currency":"USD","day_rate":7})"))
                  .error()
                  .code,
              Code::UnknownType);

    ASSERT_TRUE(registry.add(std::make_unique<TestDoubleRule>()).ok());

    const PaymentConfig doubled =
        load(registry, R"({"type":"test_double","currency":"USD","day_rate":7})");
    EXPECT_EQ(registry.cost(doubled, work({0, 1, 2}, {})).value().total().value().minor_units(),
              42);
    // Rules registered earlier are unaffected.
    EXPECT_EQ(registry.cost(flat, work({0}, {})).value().total().value().minor_units(), 50000);
    // The new rule's own schema is enforced by the same loader.
    expect_error(registry, R"({"type":"test_double","currency":"USD","day_rate":-7})",
                 Code::NegativeAmount, "day_rate");
}
