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

#include <ql/exercise.hpp>
#include <ql/experimental/fxslv/fxfdvanillaengine.hpp>
#include <ql/experimental/fxslv/fxpositionpricer.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <algorithm>
#include <cmath>

namespace QuantLib {

    FxBlackInputs fxBlackInputs(const FxPairMarket& market, const Date& expiry, Real strike) {
        QL_REQUIRE(expiry > market.asOf(),
                   "the option expired on " << expiry << ", the market is of " << market.asOf());
        const auto process = market.blackProcess();
        const DiscountFactor foreign = process->dividendYield()->discount(expiry);
        const DiscountFactor domestic = process->riskFreeRate()->discount(expiry);
        const Real variance = process->blackVolatility()->blackVariance(expiry, strike);
        return {process->x0() * foreign / domestic, std::sqrt(variance), domestic};
    }

    // Black

    FxBlackVanillaPricer::FxBlackVanillaPricer(Option::Type type,
                                               Real strike,
                                               Date expiry,
                                               Real notional)
    : terms_{type, strike, expiry, notional} {
        QL_REQUIRE(strike > 0.0, "the strike must be positive, got " << strike);
    }

    FxBlackVanillaPricer::FxBlackVanillaPricer(const VanillaOption& option, Real notional)
    : terms_{Option::Call, 0.0, Date(), notional} {
        const auto payoff = ext::dynamic_pointer_cast<PlainVanillaPayoff>(option.payoff());
        QL_REQUIRE(payoff, "a plain vanilla payoff is needed for Black");
        QL_REQUIRE(option.exercise()->type() == Exercise::European,
                   "a European option is needed for Black");
        terms_ = {payoff->optionType(), payoff->strike(), option.exercise()->lastDate(), notional};
    }

    Real FxBlackVanillaPricer::value(const FxPairMarket& market) const {
        const FxBlackInputs x = fxBlackInputs(market, terms_.expiry, terms_.strike);
        return terms_.notional *
               blackFormula(terms_.type, terms_.strike, x.forward, x.totalVol, x.discount);
    }

    // local vol

    FxLocalVolVanillaPricer::FxLocalVolVanillaPricer(const VanillaOption& option,
                                                     FxPairMarket market,
                                                     Real notional,
                                                     Size tGrid,
                                                     Size xGrid,
                                                     Volatility localVolFallback)
    : payoff_(ext::dynamic_pointer_cast<StrikedTypePayoff>(option.payoff())),
      exercise_(option.exercise()), market_(std::move(market)), notional_(notional), tGrid_(tGrid),
      xGrid_(xGrid), localVolFallback_(localVolFallback) {
        QL_REQUIRE(payoff_, "a striked payoff is needed");
        QL_REQUIRE(exercise_, "no exercise given");
    }

    ext::shared_ptr<FdmMesher> FxLocalVolVanillaPricer::mesher(const FxPairMarket& market) const {
        auto make = [&](const FxPairMarket& m) {
            const auto process = m.blackProcess();
            return FxFdBlackScholesVanillaEngine::makeMesher(
                process, process->time(exercise_->lastDate()), payoff_->strike(), xGrid_);
        };
        if (market.asOf() != market_.asOf())
            return make(market);
        if (!mesher_)
            mesher_ = make(market_);
        return mesher_;
    }

    ext::shared_ptr<GeneralizedBlackScholesProcess>
    FxLocalVolVanillaPricer::localVol(const FxPairMarket& market) const {
        return market.localVolProcess(localVolFallback_);
    }

    Real FxLocalVolVanillaPricer::value(const FxPairMarket& market) const {
        QL_REQUIRE(exercise_->lastDate() > market.asOf(),
                   "the option expired on " << exercise_->lastDate() << ", the market is of "
                                            << market.asOf());
        // an exercise window open before the market's date opens on it: the
        // market's clock does not reach back
        ext::shared_ptr<Exercise> exercise = exercise_;
        const auto american = ext::dynamic_pointer_cast<AmericanExercise>(exercise_);
        if (american && american->dates().front() < market.asOf())
            exercise = ext::make_shared<AmericanExercise>(market.asOf(), american->lastDate(),
                                                          american->payoffAtExpiry());
        VanillaOption option(payoff_, exercise);
        option.setPricingEngine(ext::make_shared<FxFdBlackScholesVanillaEngine>(
            localVol(market), mesher(market), tGrid_, true));
        return notional_ * option.NPV();
    }

    // frozen local vol

    FxFrozenLocalVolVanillaPricer::FxFrozenLocalVolVanillaPricer(const VanillaOption& option,
                                                                 FxPairMarket market,
                                                                 Real notional,
                                                                 Size tGrid,
                                                                 Size xGrid,
                                                                 Volatility localVolFallback,
                                                                 Size timePoints,
                                                                 Size strikePoints,
                                                                 Real strikeSpread)
    : FxLocalVolVanillaPricer(option, std::move(market), notional, tGrid, xGrid, localVolFallback),
      timePoints_(timePoints), strikePoints_(strikePoints), strikeSpread_(strikeSpread) {
        QL_REQUIRE(timePoints_ >= 2, "at least 2 time points needed");
        QL_REQUIRE(strikePoints_ >= 2, "at least 2 strike points needed");
        QL_REQUIRE(strikeSpread_ > 0.0, "the strike spread must be positive");
    }

    ext::shared_ptr<FixedLocalVolSurface>
    FxFrozenLocalVolVanillaPricer::frozen(const FxPairMarket& market) const {
        // on the base market's date, the grid is the base market's and the
        // local vol that of the market moved back to the base spot
        const bool baseDate = market.asOf() == this->market().asOf();
        const FxPairMarket& reference = baseDate ? this->market() : market;
        const Real S = reference.spot();
        const FxPairMarket sampled = market.spot() == S ? market : market.withSpot(S);

        const auto black = reference.blackProcess();
        const Time T = black->time(exercise()->lastDate());
        QL_REQUIRE(T > 0.0, "option has expired; cannot build local vol grid");

        // local vol steps at the pillars (forward variance is flat between
        // them), and the frozen surface interpolates linearly between its
        // times: a point either side of each pillar keeps each step a step.
        // The last point is just before the expiry: Dupire differentiates
        // forward in time, so at an expiry on a pillar it would give the
        // local vol of the interval after it.  The offset exceeds the
        // forward step of FxLocalVolSurface's time derivative (1e-4).
        const Time eps = 2.0e-4;
        std::vector<Time> times(timePoints_);
        for (Size i = 0; i < timePoints_; ++i)
            times[i] = T * (i + 1.0) / static_cast<Real>(timePoints_);
        times.back() = T - eps;
        for (const Date& pillar : reference.pillars()) {
            const Time tp = black->time(pillar);
            if (tp > 2.0 * eps && tp < T - 2.0 * eps) {
                times.push_back(tp - eps);
                times.push_back(tp + eps);
            }
        }
        std::sort(times.begin(), times.end());

        const std::vector<Volatility>& atms = reference.quotes().atms;
        Real meanAtm = 0.0;
        for (Volatility v : atms)
            meanAtm += v;
        meanAtm /= static_cast<Real>(atms.size());
        const Real halfWidth = strikeSpread_ * meanAtm * std::sqrt(T);
        std::vector<Real> strikes(strikePoints_);
        for (Size j = 0; j < strikePoints_; ++j) {
            const Real u = 2.0 * j / static_cast<Real>(strikePoints_ - 1) - 1.0;
            strikes[j] = S * std::exp(halfWidth * u);
        }

        const auto lv = sampled.localVolProcess(localVolFallback())->localVolatility();
        auto values = ext::make_shared<Matrix>(strikes.size(), times.size());
        for (Size ti = 0; ti < times.size(); ++ti)
            for (Size si = 0; si < strikes.size(); ++si)
                (*values)[si][ti] = lv->localVol(times[ti], strikes[si], true);
        auto result = ext::make_shared<FixedLocalVolSurface>(market.asOf(), times, strikes, values,
                                                             market.tradingTimeDayCounter());
        result->enableExtrapolation();
        return result;
    }

    ext::shared_ptr<GeneralizedBlackScholesProcess>
    FxFrozenLocalVolVanillaPricer::localVol(const FxPairMarket& market) const {
        const auto black = market.blackProcess();
        return ext::make_shared<GeneralizedBlackScholesProcess>(
            black->stateVariable(), black->dividendYield(), black->riskFreeRate(),
            black->blackVolatility(), Handle<LocalVolTermStructure>(frozen(market)));
    }

}
