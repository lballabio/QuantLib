/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Raghav Subbarao

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include <ql/experimental/fxslv/fxmarketchange.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/yield/zerospreadedtermstructure.hpp>
#include <cmath>
#include <utility>

namespace QuantLib {

    // Relative spot change

    FxSpotChange::FxSpotChange(ext::shared_ptr<FxSurfaceDynamics> dynamics, Real step)
    : dynamics_(std::move(dynamics)), step_(step) {
        QL_REQUIRE(dynamics_ != nullptr, "no surface dynamics given");
        QL_REQUIRE(step_ > 0.0, "the spot step must be positive, got " << step_);
    }

    std::string FxSpotChange::name() const { return "spot (" + dynamics_->name() + ")"; }

    FxPairMarket FxSpotChange::applied(const FxPairMarket& market, Real size) const {
        QL_REQUIRE(size > -1.0, "a relative spot move of " << size << " leaves no spot");
        return dynamics_->marketAfter(market, market.spot() * (1.0 + size));
    }

    Real FxSpotChange::measured(const FxPairMarket& from, const FxPairMarket& to) const {
        return to.spot() / from.spot() - 1.0;
    }

    // vol quotes

    namespace {

        // <a, b> over every quote
        Real dot(const FxVolQuotes& a, const FxVolQuotes& b) {
            Real s = 0.0;
            for (Size i = 0; i < a.atms.size(); ++i) {
                s += a.atms[i] * b.atms[i];
                for (Size j = 0; j < a.riskReversals[i].size(); ++j)
                    s += a.riskReversals[i][j] * b.riskReversals[i][j];
                for (Size j = 0; j < a.butterflies[i].size(); ++j)
                    s += a.butterflies[i][j] * b.butterflies[i][j];
            }
            return s;
        }

    }

    FxVolQuoteChange::FxVolQuoteChange(FxVolQuoteShift shift, Real step)
    : shift_(std::move(shift)), step_(step) {
        QL_REQUIRE(step_ > 0.0, "the step of " << shift_.name << " must be positive, got "
                                               << step_);
        QL_REQUIRE(dot(shift_.direction, shift_.direction) > 0.0,
                   "the shift " << shift_.name << " has no direction");
    }

    FxPairMarket FxVolQuoteChange::applied(const FxPairMarket& market, Real size) const {
        return market.withQuotes(shift_.applied(market.quotes(), size));
    }

    Real FxVolQuoteChange::measured(const FxPairMarket& from, const FxPairMarket& to) const {
        const bool sameFlies = from.conventions().flyType() == to.conventions().flyType();
        const FxVolQuotes a = sameFlies ? from.quotes() : from.smileStrangles().quotes();
        const FxVolQuotes b = sameFlies ? to.quotes() : to.smileStrangles().quotes();
        QL_REQUIRE(a.tenors == b.tenors && a.deltas == b.deltas,
                   "the markets quote different tenors or deltas");
        // the change b - a, as a shift of a by -1 in the direction a
        const FxVolQuotes delta = FxVolQuoteShift{"", a}.applied(b, -1.0);
        return dot(delta, shift_.direction) / dot(shift_.direction, shift_.direction);
    }

    // rates

    namespace {

        const Handle<YieldTermStructure>& curveOf(const FxPairMarket& m, FxRateChange::Curve c) {
            return c == FxRateChange::Domestic ? m.domesticCurve() : m.foreignCurve();
        }

    }

    FxRateChange::FxRateChange(Curve curve, Real step) : curve_(curve), step_(step) {
        QL_REQUIRE(step_ > 0.0, "the rate step must be positive, got " << step_);
    }

    std::string FxRateChange::name() const {
        return curve_ == Domestic ? "domestic rate" : "foreign rate";
    }

    FxPairMarket FxRateChange::applied(const FxPairMarket& market, Real size) const {
        const Handle<YieldTermStructure>& base = curveOf(market, curve_);
        const Handle<YieldTermStructure> shifted(ext::make_shared<ZeroSpreadedTermStructure>(
            base, makeQuoteHandle(size), Continuous, NoFrequency, base->dayCounter()));
        return curve_ == Domestic ? market.withCurves(market.foreignCurve(), shifted) :
                                    market.withCurves(shifted, market.domesticCurve());
    }

    Real FxRateChange::measured(const FxPairMarket& from, const FxPairMarket& to) const {
        const FxSettleConvention& settlement = from.conventions().settlement();
        const Date spot = settlement.valueDate(from.asOf());
        const YieldTermStructure& a = **curveOf(from, curve_);
        const YieldTermStructure& b = **curveOf(to, curve_);
        Real sum = 0.0;
        for (const Date& pillar : from.pillars()) {
            const Date delivery = settlement.valueDate(pillar);
            // the zero rate from spot to delivery, on each curve's own clock
            auto rate = [&](const YieldTermStructure& c) {
                const Time t = c.timeFromReference(delivery) - c.timeFromReference(spot);
                return -std::log(c.discount(delivery, true) / c.discount(spot, true)) / t;
            };
            sum += rate(b) - rate(a);
        }
        return sum / static_cast<Real>(from.pillars().size());
    }

    // roll, decay and roll-down

    namespace {

        // the date a whole number of business days after the market's
        Date rolledDate(const FxPairMarket& market, Real size) {
            const auto days = static_cast<Integer>(std::lround(size));
            QL_REQUIRE(days >= 0 && std::fabs(size - days) < 1.0e-12,
                       "the roll is by a whole number of business days, got " << size);
            const Calendar& calendar = market.conventions().settlement().calendar();
            return calendar.advance(market.asOf(), days, Days);
        }

        Real businessDays(const FxPairMarket& from, const Date& to) {
            const Calendar& calendar = from.conventions().settlement().calendar();
            QL_REQUIRE(to >= from.asOf(), "the roll runs forward in time");
            const auto days =
                static_cast<Integer>(calendar.businessDaysBetween(from.asOf(), to, false, true));
            QL_REQUIRE(calendar.advance(from.asOf(), days, Days) == to,
                       "no roll by business days from " << from.asOf() << " to " << to
                                                        << ", which is not a business day");
            return days;
        }

    }

    FxPairMarket FxRollChange::applied(const FxPairMarket& market, Real size) const {
        const Date next = rolledDate(market, size);
        return next == market.asOf() ? market : market.rolled(next);
    }

    Real FxRollChange::measured(const FxPairMarket& from, const FxPairMarket& to) const {
        return businessDays(from, to.asOf());
    }

    FxPairMarket FxDecayChange::applied(const FxPairMarket& market, Real size) const {
        const Date next = rolledDate(market, size);
        return next == market.asOf() ? market : market.decayed(next);
    }

    Real FxDecayChange::measured(const FxPairMarket& from, const FxPairMarket& to) const {
        return businessDays(from, to.asOf());
    }

    FxRollDownChange::FxRollDownChange(FxPairMarket base) : base_(std::move(base)) {}

    FxPairMarket FxRollDownChange::applied(const FxPairMarket& market, Real size) const {
        const Date next = rolledDate(base_, size);
        QL_REQUIRE(market.asOf() == next,
                   "the roll-down by " << size << " business days from " << base_.asOf()
                                       << " is to " << next << ", not to the market's date ("
                                       << market.asOf() << ")");
        if (next == base_.asOf())
            return market;
        return market.withQuotes(base_.rolled(next).quotes());
    }

    Real FxRollDownChange::measured(const FxPairMarket& from, const FxPairMarket&) const {
        return businessDays(base_, from.asOf());
    }

    // the standard changes

    namespace {

        std::vector<ext::shared_ptr<FxMarketChange>>
        changes(const FxPairMarket& market,
                const ext::shared_ptr<FxSurfaceDynamics>& dynamics,
                const std::vector<FxVolQuoteShift>& shifts,
                Real spotStep,
                Real volStep,
                Real rateStep) {
            std::vector<ext::shared_ptr<FxMarketChange>> result = {
                ext::make_shared<FxDecayChange>(), ext::make_shared<FxRollDownChange>(market),
                ext::make_shared<FxSpotChange>(dynamics, spotStep)};
            for (const FxVolQuoteShift& s : shifts)
                result.push_back(ext::make_shared<FxVolQuoteChange>(s, volStep));
            result.push_back(ext::make_shared<FxRateChange>(FxRateChange::Domestic, rateStep));
            result.push_back(ext::make_shared<FxRateChange>(FxRateChange::Foreign, rateStep));
            return result;
        }

    }

    std::vector<ext::shared_ptr<FxMarketChange>>
    fxStandardChanges(const FxPairMarket& market,
                      const ext::shared_ptr<FxSurfaceDynamics>& dynamics,
                      const FxVolQuoteWeightings& weightings,
                      Real spotStep,
                      Real volStep,
                      Real rateStep) {
        return changes(market, dynamics,
                       {fxAtmShift(market, weightings.atm),
                        fxRiskReversalShift(market, weightings.riskReversals),
                        fxButterflyShift(market, weightings.butterflies)},
                       spotStep, volStep, rateStep);
    }

    std::vector<ext::shared_ptr<FxMarketChange>>
    fxBucketedChanges(const FxPairMarket& market,
                      const ext::shared_ptr<FxSurfaceDynamics>& dynamics,
                      Real spotStep,
                      Real volStep,
                      Real rateStep) {
        return changes(market, dynamics, fxBucketedShifts(market), spotStep, volStep, rateStep);
    }

}
