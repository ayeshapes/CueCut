#include "cuecut/engine/cost_breakdown.hpp"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace cuecut::engine {

namespace {

using ComponentSums = std::array<std::optional<Money>, kCostComponents.size()>;
using ResourceSums = std::map<std::string, Money, std::less<>>;

Status breakdown_error(std::string message, std::string context) {
    return Status::error(StatusCode::InvalidArgument, std::move(message),
                         "cost breakdown: " + std::move(context));
}

bool is_component(CostComponent component) noexcept {
    return static_cast<std::size_t>(component) < kCostComponents.size();
}

Status currencies_differ(const CostBreakdown& a, const CostBreakdown& b) {
    return breakdown_error(
        "breakdowns in different currencies cannot be combined or compared",
        std::string{a.currency().code()} + " and " + std::string{b.currency().code()});
}

// slot += amount, through money.hpp's checked add. An empty slot starts from zero.
Status add_into(std::optional<Money>& slot, const Money& amount) {
    const Money start = slot.has_value() ? *slot : Money::zero(amount.currency());
    const Result<Money> sum = add(start, amount);
    if (!sum.ok()) {
        return sum.status();
    }
    slot = sum.value();
    return Status{};
}

Result<ComponentSums> sums_by_component(const CostBreakdown& breakdown) {
    ComponentSums sums;
    for (const CostLine& line : breakdown.lines()) {
        if (Status s = add_into(sums[static_cast<std::size_t>(line.component())], line.amount());
            !s.ok()) {
            return s;
        }
    }
    return sums;
}

Result<ResourceSums> sums_by_resource(const CostBreakdown& breakdown) {
    ResourceSums sums;
    for (const CostLine& line : breakdown.lines()) {
        auto slot = sums.try_emplace(line.resource_id(), Money::zero(line.amount().currency()));
        const Result<Money> sum = add(slot.first->second, line.amount());
        if (!sum.ok()) {
            return sum.status();
        }
        slot.first->second = sum.value();
    }
    return sums;
}

}  // namespace

std::string_view component_name(CostComponent component) noexcept {
    switch (component) {
        case CostComponent::ActorWorking:
            return "ACTOR_WORKING";
        case CostComponent::ActorHold:
            return "ACTOR_HOLD";
        case CostComponent::ActorPickupFee:
            return "ACTOR_PICKUP_FEE";
        case CostComponent::Location:
            return "LOCATION";
        case CostComponent::CompanyMove:
            return "COMPANY_MOVE";
        case CostComponent::Overtime:
            return "OVERTIME";
    }
    return "UNKNOWN";
}

Status CostBreakdown::add_line(CostLineSpec spec) noexcept {
    if (!is_component(spec.component)) {
        return breakdown_error("a line needs a known component",
                               "component=" + std::to_string(static_cast<int>(spec.component)));
    }
    if (spec.amount.currency() != currency_) {
        return breakdown_error("a line must be in the breakdown's currency",
                               "resource=" + spec.resource_id +
                                   ", line currency=" + std::string{spec.amount.currency().code()} +
                                   ", breakdown currency=" + std::string{currency_.code()});
    }
    if (spec.resource_id.empty()) {
        return breakdown_error(
            "a line needs a resource id",
            std::string{"component="} + std::string{component_name(spec.component)});
    }
    if (spec.days.empty()) {
        return breakdown_error("a line needs at least one day", "resource=" + spec.resource_id);
    }
    lines_.push_back(CostLine{std::move(spec)});
    return Status{};
}

Result<Money> CostBreakdown::total() const noexcept {
    std::optional<Money> sum;
    for (const CostLine& line : lines_) {
        if (Status s = add_into(sum, line.amount()); !s.ok()) {
            return s;
        }
    }
    return sum.has_value() ? *sum : Money::zero(currency_);
}

Result<Money> CostBreakdown::total_for(CostComponent component) const noexcept {
    if (!is_component(component)) {
        return breakdown_error("unknown component",
                               "component=" + std::to_string(static_cast<int>(component)));
    }
    std::optional<Money> sum;
    for (const CostLine& line : lines_) {
        if (line.component() == component) {
            if (Status s = add_into(sum, line.amount()); !s.ok()) {
                return s;
            }
        }
    }
    return sum.has_value() ? *sum : Money::zero(currency_);
}

Result<Money> CostBreakdown::total_for_resource(std::string_view resource_id) const noexcept {
    std::optional<Money> sum;
    for (const CostLine& line : lines_) {
        if (line.resource_id() == resource_id) {
            if (Status s = add_into(sum, line.amount()); !s.ok()) {
                return s;
            }
        }
    }
    return sum.has_value() ? *sum : Money::zero(currency_);
}

Result<std::vector<ComponentTotal>> CostBreakdown::component_totals() const noexcept {
    const Result<ComponentSums> sums = sums_by_component(*this);
    if (!sums.ok()) {
        return sums.status();
    }
    std::vector<ComponentTotal> totals;
    for (const CostComponent component : kCostComponents) {
        const std::optional<Money>& sum = sums.value()[static_cast<std::size_t>(component)];
        if (sum.has_value()) {
            totals.push_back(ComponentTotal{component, *sum});
        }
    }
    return totals;
}

Result<std::vector<ResourceTotal>> CostBreakdown::resource_totals() const noexcept {
    const Result<ResourceSums> sums = sums_by_resource(*this);
    if (!sums.ok()) {
        return sums.status();
    }
    std::vector<ResourceTotal> totals;
    for (const auto& [resource_id, amount] : sums.value()) {
        totals.push_back(ResourceTotal{resource_id, amount});
    }
    return totals;
}

namespace {

CostLineSpec spec_of(const CostLine& line, const Money& amount) {
    return CostLineSpec{line.component(), line.resource_id(), line.days(), amount, line.note()};
}

}  // namespace

Result<CostBreakdown> add(const CostBreakdown& a, const CostBreakdown& b) noexcept {
    if (a.currency() != b.currency()) {
        return currencies_differ(a, b);
    }
    CostBreakdown combined = a;
    for (const CostLine& line : b.lines()) {
        if (Status s = combined.add_line(spec_of(line, line.amount())); !s.ok()) {
            return s;
        }
    }
    return combined;
}

Result<CostBreakdown> subtract(const CostBreakdown& a, const CostBreakdown& b) noexcept {
    if (a.currency() != b.currency()) {
        return currencies_differ(a, b);
    }
    CostBreakdown result = a;
    for (const CostLine& line : b.lines()) {
        const Result<Money> credit = negate(line.amount());
        if (!credit.ok()) {
            return credit.status();
        }
        if (Status s = result.add_line(spec_of(line, credit.value())); !s.ok()) {
            return s;
        }
    }
    return result;
}

Result<CostDiff> diff(const CostBreakdown& before, const CostBreakdown& after) noexcept {
    if (before.currency() != after.currency()) {
        return currencies_differ(before, after);
    }
    const Currency& currency = before.currency();

    const Result<Money> before_total = before.total();
    if (!before_total.ok()) {
        return before_total.status();
    }
    const Result<Money> after_total = after.total();
    if (!after_total.ok()) {
        return after_total.status();
    }
    const Result<Money> total_delta = subtract(after_total.value(), before_total.value());
    if (!total_delta.ok()) {
        return total_delta.status();
    }

    CostDiff result{before_total.value(), after_total.value(), total_delta.value(), {}, {}};

    const Result<ComponentSums> before_components = sums_by_component(before);
    if (!before_components.ok()) {
        return before_components.status();
    }
    const Result<ComponentSums> after_components = sums_by_component(after);
    if (!after_components.ok()) {
        return after_components.status();
    }
    for (const CostComponent component : kCostComponents) {
        const auto slot = static_cast<std::size_t>(component);
        const Money was = before_components.value()[slot].value_or(Money::zero(currency));
        const Money now = after_components.value()[slot].value_or(Money::zero(currency));
        const Result<Money> delta = subtract(now, was);
        if (!delta.ok()) {
            return delta.status();
        }
        if (delta.value().minor_units() != 0) {
            result.components.push_back(ComponentDelta{component, was, now, delta.value()});
        }
    }

    const Result<ResourceSums> before_resources = sums_by_resource(before);
    if (!before_resources.ok()) {
        return before_resources.status();
    }
    const Result<ResourceSums> after_resources = sums_by_resource(after);
    if (!after_resources.ok()) {
        return after_resources.status();
    }
    // Every resource of either side, by id: merge the two sorted maps.
    ResourceSums all = before_resources.value();
    for (const auto& entry : after_resources.value()) {
        all.try_emplace(entry.first, Money::zero(currency));
    }
    for (const auto& entry : all) {
        const auto was_it = before_resources.value().find(entry.first);
        const auto now_it = after_resources.value().find(entry.first);
        const Money was =
            was_it == before_resources.value().end() ? Money::zero(currency) : was_it->second;
        const Money now =
            now_it == after_resources.value().end() ? Money::zero(currency) : now_it->second;
        const Result<Money> delta = subtract(now, was);
        if (!delta.ok()) {
            return delta.status();
        }
        if (delta.value().minor_units() != 0) {
            result.resources.push_back(ResourceDelta{entry.first, was, now, delta.value()});
        }
    }
    return result;
}

}  // namespace cuecut::engine
