/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Abdelmalik Berrada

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
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/math/randomnumbers/lmssobolrsg.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/pricingengines/vanilla/stratifiedgarchengine.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace QuantLib {

    namespace {

        struct GarchStratum {
            Size samples = 1;
            Real probability = 1.0;
            double designMass = 1.0;
        };

        // At a fixed 10% design probability the odds are 9:1. Using relative
        // masses keeps equal event counts tied and the grids fixed when fitting p.
        // Only the true pattern probabilities enter the price.
        std::vector<GarchStratum> garchStrata(Size steps, Size samples, Real p) {
            std::vector<GarchStratum> strata(Size(1) << steps);
            QL_REQUIRE(samples >= strata.size(), "need at least " << strata.size() << " paths");

            for (Size i = 0; i < strata.size(); ++i) {
                for (Size j = 0; j < steps; ++j) {
                    if ((i >> j) & 1U) {
                        strata[i].probability *= p;
                    } else {
                        strata[i].probability *= 1.0 - p;
                        strata[i].designMass *= 9.0;
                    }
                }
            }

            // Double the affordable stratum with the largest design mass per point.
            Size remaining = samples - strata.size();
            while (remaining != 0) {
                Size best = 0;
                double largest = 0.0;
                for (Size i = 0; i < strata.size(); ++i) {
                    const auto& s = strata[i];
                    const double density = s.designMass / static_cast<double>(s.samples);
                    if (s.samples <= remaining && density > largest) {
                        best = i;
                        largest = density;
                    }
                }
                remaining -= strata[best].samples;
                strata[best].samples *= 2;
            }
            return strata;
        }

        // The centering term of the standardized mixture cancels against
        // the same term in the log moment generating function.
        struct GarchStep {
            Real stdDev, stressStdDev, shift, logMean, stressLogMean, drift;

            GarchStep(Real stdDev, const StratifiedGarchEngine::Stress& stress)
            : stdDev(stdDev), stressStdDev(stdDev * stress.scale), shift(stdDev * stress.shift),
              logMean(0.5 * stdDev * stdDev),
              stressLogMean(0.5 * stressStdDev * stressStdDev - shift) {
                const Real p = stress.probability;
                if (p == 0.0) {
                    drift = logMean;
                    return;
                }
                const Real peak = std::max(logMean, stressLogMean);
                drift = peak + std::log((1.0 - p) * std::exp(logMean - peak) +
                                        p * std::exp(stressLogMean - peak));
            }

            Real logReturn(Real z, bool stress) const {
                if (stress)
                    return stressStdDev * z - shift - drift;
                return stdDev * z - drift;
            }
        };

    }

    StratifiedGarchEngine::StratifiedGarchEngine(Handle<Quote> forward,
                                                 Handle<YieldTermStructure> discountCurve,
                                                 Calendar calendar,
                                                 Variance variance,
                                                 Premium premium,
                                                 Stress stress,
                                                 Size samples,
                                                 std::uint32_t seed,
                                                 Sampling sampling,
                                                 ForwardAdjustment adjustment)
    : forward_(std::move(forward)), discountCurve_(std::move(discountCurve)),
      calendar_(std::move(calendar)), variance_(std::move(variance)), premium_(std::move(premium)),
      stress_(stress), samples_(samples), seed_(seed), sampling_(sampling),
      adjustment_(adjustment) {
        QL_REQUIRE(!calendar_.empty(), "empty trading calendar");
        QL_REQUIRE(samples > 0 && (samples & (samples - 1)) == 0 &&
                       samples <= (1U << LmsSobolRsg::bits),
                   "expected a positive power of two within the Sobol period");
        QL_REQUIRE(sampling == Sampling::Stratified || sampling == Sampling::StratifiedAntithetic ||
                       sampling == Sampling::Sobol || sampling == Sampling::SobolAntithetic,
                   "unknown GARCH sampling rule");
        QL_REQUIRE(adjustment == ForwardAdjustment::MatchMean ||
                       adjustment == ForwardAdjustment::Unadjusted,
                   "unknown forward adjustment");
        const auto& v = variance_;
        QL_REQUIRE(v.omega > 0.0 && std::isfinite(v.omega) && v.alpha >= 0.0 && v.beta >= 0.0 &&
                       std::isfinite(v.lambda),
                   "invalid GARCH coefficients");
        QL_REQUIRE(v.slowWeight >= 0.0 && v.slowWeight <= 1.0, "invalid slow weight");
        QL_REQUIRE(v.fastPersistence >= 0.0 && v.fastPersistence <= v.slowPersistence &&
                       v.slowPersistence < 1.0,
                   "invalid component persistences");
        const Real rho = v.beta + v.alpha * v.gamma * v.gamma;
        QL_REQUIRE(rho < 1.0, "non-stationary GARCH parameters");
        QL_REQUIRE((1.0 - v.fastPersistence) * (1.0 - v.beta) <= 1.0 - rho,
                   "negative variance lag coefficient");
        QL_REQUIRE(std::isfinite(premium_.level) && std::fabs(premium_.persistence) < 1.0 &&
                       premium_.sigma >= 0.0 && std::isfinite(premium_.sigma),
                   "invalid variance premium dynamics");
        QL_REQUIRE(stress.probability >= 0.0 && stress.probability <= 1.0 && stress.scale > 0.0 &&
                       std::isfinite(stress.scale) && stress.shift >= 0.0 &&
                       std::isfinite(stress.shift),
                   "invalid stress distribution");

        // A single standardized normal has no event indicators.
        if (stress.probability == 0.0 || stress.probability == 1.0)
            stress_ = {0.0, 0.0, 1.0};

        registerWith(forward_);
        registerWith(discountCurve_);
        registerWith(v.fast);
        registerWith(v.slow);
        registerWith(premium_.state);
    }

    void StratifiedGarchEngine::calculate() const {
        QL_REQUIRE(arguments_.exercise->type() == Exercise::European,
                   "only European exercise supported");
        const auto payoff = ext::dynamic_pointer_cast<PlainVanillaPayoff>(arguments_.payoff);
        QL_REQUIRE(payoff, "plain-vanilla payoff required");
        results_.value =
            prices(payoff->optionType(), arguments_.exercise->lastDate(), {payoff->strike()})
                .front();
    }

    std::vector<Real> StratifiedGarchEngine::prices(Option::Type type,
                                                    const Date& expiry,
                                                    const std::vector<Real>& strikes) const {
        QL_REQUIRE(type == Option::Call || type == Option::Put, "unknown option type");
        QL_REQUIRE(!strikes.empty(), "no strikes supplied");
        for (Real strike : strikes)
            QL_REQUIRE(strike >= 0.0 && std::isfinite(strike), "invalid strike");
        const auto days =
            calendar_.businessDaysBetween(discountCurve_->referenceDate(), expiry, false, true);
        QL_REQUIRE(days > 0, "no trading sessions to expiry");
        const DiscountFactor discount = discountCurve_->discount(expiry);
        const Real forward = forward_->value();
        const auto& v = variance_;
        const Real fast = v.fast->value(), slow = v.slow->value();
        const Real state = premium_.state->value();
        QL_REQUIRE(forward > 0.0 && std::isfinite(forward), "invalid forward");
        QL_REQUIRE(fast > 0.0 && slow > 0.0 && std::isfinite(fast) && std::isfinite(slow),
                   "invalid initial variance");
        QL_REQUIRE(std::isfinite(state), "invalid premium state");

        const Real p = stress_.probability;
        const Real variance = (1.0 - p) + p * stress_.scale * stress_.scale +
                              p * (1.0 - p) * stress_.shift * stress_.shift;
        const auto scale = [&](Real h, Real a) -> Real {
            const Real s = std::sqrt(h * std::exp(premium_.level + a) / variance);
            QL_ENSURE(s > 0.0 && std::isfinite(s), "invalid conditional standard deviation");
            return s;
        };
        const auto average = [&](Real x, Real y) -> Real {
            return (1.0 - v.slowWeight) * x + v.slowWeight * y;
        };
        std::vector<Real> result(strikes.size(), 0.0);
        // Both conditional forwards are common to the whole strike vector.
        const auto accumulate = [&](Real f, Real sd, Real weight) {
            const GarchStep last(sd, stress_);
            const Real ordinary = f * std::exp(last.logMean - last.drift);
            const Real stressed = f * std::exp(last.stressLogMean - last.drift);
            for (Size k = 0; k < strikes.size(); ++k) {
                Real price = (1.0 - p) * blackFormula(type, strikes[k], ordinary, last.stdDev);
                if (p > 0.0)
                    price += p * blackFormula(type, strikes[k], stressed, last.stressStdDev);
                result[k] += weight * price;
            }
        };
        if (days == 1) {
            accumulate(forward, scale(average(fast, slow), state), discount);
            return result;
        }

        const Real rho = v.beta + v.alpha * v.gamma * v.gamma;
        const Real fastRate = (1.0 - v.fastPersistence) / (1.0 - rho);
        const Real slowRate = (1.0 - v.slowPersistence) / (1.0 - rho);
        const auto nextVariance = [&](Real x, Real rate, Real z) -> Real {
            const Real shock = z - v.gamma * std::sqrt(x);
            return rate * (v.omega + v.alpha * shock * shock) + (1.0 - rate * (1.0 - v.beta)) * x;
        };

        const Size steps = days - 1;
        const bool stratified = p > 0.0 && (sampling_ == Sampling::Stratified ||
                                            sampling_ == Sampling::StratifiedAntithetic);
        const bool paired =
            sampling_ == Sampling::StratifiedAntithetic || sampling_ == Sampling::SobolAntithetic;
        const Size fixed = stratified ? std::min<Size>(4, steps) : 0;
        const auto strata = garchStrata(fixed, samples_, p);
        const auto seeds = stratified ? LmsSobolRsg::scrambleSeeds(seed_, strata.size()) :
                                        std::vector<std::uint32_t>{seed_};
        const MaddockInverseCumulativeNormal normal;
        std::vector<Real> shocks(2 * steps);
        std::vector<bool> events(steps);

        struct TerminalState {
            Real weight, multiplier, scale;
        };
        const bool matchMean = adjustment_ == ForwardAdjustment::MatchMean;
        std::vector<TerminalState> paths;
        if (matchMean)
            paths.reserve(samples_);
        Real mean = 0.0;
        for (Size i = 0; i < strata.size(); ++i) {
            const auto& stratum = strata[i];
            const Real weight = stratum.probability / stratum.samples;
            LmsSobolRsg net(3 * steps - fixed, seeds[i]);
            const Size copies = paired && stratum.samples > 1 ? 2 : 1;
            for (Size n = 0; n < stratum.samples / copies; ++n) {
                const auto& u = net.nextSequence().value;
                // The ordinary control interleaves the indicator with the
                // Gaussian coordinates. Within strata, indicators come last.
                for (Size j = 0; j < steps; ++j) {
                    const Size offset = (stratified ? 2 : 3) * j;
                    for (Size k = 0; k < 2; ++k)
                        shocks[2 * j + k] =
                            normal(std::clamp<Real>(u[offset + k], 1e-15, 1.0 - 1e-15));
                    if (j < fixed)
                        events[j] = ((i >> j) & 1U) != 0;
                    else
                        events[j] = u[stratified ? 2 * steps + j - fixed : offset + 2] < p;
                }
                for (Size copy = 0; copy < copies; ++copy) {
                    const Real sign = copy == 0 ? 1.0 : -1.0;
                    Real x = fast, y = slow, a = state, logForward = 0.0;
                    for (Size j = 0; j < steps; ++j) {
                        const Real h = average(x, y);
                        const GarchStep step(scale(h, a), stress_);
                        const Real r = step.logReturn(sign * shocks[2 * j], events[j]);
                        const Real z = (r - (v.lambda - 0.5) * h) / std::sqrt(h);
                        logForward += r;
                        x = nextVariance(x, fastRate, z);
                        y = nextVariance(y, slowRate, z);
                        a = premium_.persistence * a + premium_.sigma * sign * shocks[2 * j + 1];
                    }
                    const Real multiplier = std::exp(logForward);
                    QL_ENSURE(multiplier > 0.0 && std::isfinite(multiplier),
                              "invalid simulated forward multiplier");
                    const Real sd = scale(average(x, y), a);
                    if (matchMean) {
                        mean += weight * multiplier;
                        paths.push_back({weight, multiplier, sd});
                    } else {
                        accumulate(forward * multiplier, sd, weight);
                    }
                }
            }
        }

        // Match the input forward on this finite grid, preserving put-call
        // parity and a common distribution across strikes for a fixed seed.
        if (matchMean) {
            QL_ENSURE(mean > 0.0 && std::isfinite(mean), "invalid simulated forward mean");
            const Real factor = forward / mean;
            for (const auto& path : paths)
                accumulate(factor * path.multiplier, path.scale, path.weight);
        }
        for (auto& price : result)
            price *= discount;
        return result;
    }

}
