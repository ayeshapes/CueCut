#include "standard_constraints.hpp"

#include <string>
#include <utility>

#include "cuecut/engine/status.hpp"

namespace cuecut::cli {

namespace {

using engine::ConstraintParams;
using engine::ConstraintSet;
using engine::ConstraintSpec;
using engine::ConstraintType;
using engine::Status;
using engine::Strength;

Status add_hard(ConstraintSet& set, ConstraintType type, std::string tag, ConstraintParams params) {
    ConstraintSpec::Spec spec;
    spec.type = type;
    spec.strength = Strength::Hard;
    spec.params = std::move(params);
    spec.weight = 0;
    spec.tag = std::move(tag);
    engine::Result<ConstraintSpec> made = ConstraintSpec::create(std::move(spec));
    if (!made.ok()) {
        return made.status();
    }
    return set.add(std::move(made).value());
}

}  // namespace

engine::Result<ConstraintSet> standard_constraints() {
    ConstraintSet set;
    const Status results[] = {
        add_hard(set, ConstraintType::Availability, "actor-availability",
                 engine::AvailabilityParams{engine::ResourceKind::Actor}),
        add_hard(set, ConstraintType::Availability, "location-availability",
                 engine::AvailabilityParams{engine::ResourceKind::Location}),
        add_hard(set, ConstraintType::ContractWindow, "contract-window", engine::NoParams{}),
        add_hard(set, ConstraintType::Dependencies, "dependencies", engine::NoParams{}),
    };
    for (const Status& status : results) {
        if (!status.ok()) {
            return status;
        }
    }
    return set;
}

}  // namespace cuecut::cli
