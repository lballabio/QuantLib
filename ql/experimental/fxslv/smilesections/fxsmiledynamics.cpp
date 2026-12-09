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

#include <ql/experimental/fxslv/smilesections/fxsmiledynamics.hpp>
#include <cmath>

namespace QuantLib {

    namespace {

        // beta = d rho / d ln K, the slope of the total vol smile
        Real totalVolSlope(const FxSmileSection& section, Rate strike) {
            QL_REQUIRE(strike > 0.0, "strike must be positive, got " << strike);
            return std::sqrt(section.exerciseTime()) * strike * section.volDerivative(strike);
        }

    }

    Real FxStickyDeltaDynamics::volForwardSensitivity(const FxSmileSection& section,
                                                      Rate strike) const {
        return -totalVolSlope(section, strike);
    }

    Real FxStickyDeltaDynamics::volForwardConvexity(const FxSmileSection& section,
                                                    Rate strike) const {
        if (!convexity_)
            return 0.0;
        // rho(K; F (1 + df)) = w(ln K - ln F - ln(1 + df)) with
        // ln(1 + df) = df - df^2/2: kappa = (beta + d beta / d ln K) / 2
        const Real h = 1.0e-4;
        const Real curvature = (totalVolSlope(section, strike * std::exp(h)) -
                                totalVolSlope(section, strike * std::exp(-h))) /
                               (2.0 * h);
        return 0.5 * (totalVolSlope(section, strike) + curvature);
    }

    Real FxSkewStickinessDynamics::volForwardSensitivity(const FxSmileSection& section,
                                                         Rate strike) const {
        return ratio_ * totalVolSlope(section, section.forward()) -
               totalVolSlope(section, strike);
    }

    Real FxModelImpliedDynamics::volForwardSensitivity(const FxSmileSection& section,
                                                       Rate strike) const {
        return section.impliedVolForwardSensitivity(strike, gammaCost_);
    }

    Real FxModelImpliedDynamics::volForwardConvexity(const FxSmileSection& section,
                                                     Rate strike) const {
        return section.impliedVolForwardConvexity(strike);
    }

    FxForwardGreeks fxBartlettGreeks(const FxSmileSection& section,
                                     const PlainVanillaPayoff& payoff,
                                     const FxSmileDynamics& dynamics,
                                     bool forwardPremium,
                                     Real notional,
                                     bool notionalInForeignCurrency) {
        const FxForwardGreeks b =
            section.fwdBlackGreeks(payoff, forwardPremium, notional, notionalInForeignCurrency);
        const Real alpha = dynamics.volForwardSensitivity(section, payoff.strike());
        const Real kappa = dynamics.volForwardConvexity(section, payoff.strike());
        FxForwardGreeks g;
        g.delta = b.delta + alpha * b.theta;
        g.theta = b.theta;
        g.gamma = b.gamma + alpha * b.vanna + alpha * alpha * b.volga + kappa * b.theta;
        g.vanna = b.vanna + 2.0 * alpha * b.volga;
        g.volga = b.volga;
        return g;
    }

    Real fxSkewStickinessRatio(const FxSmileSection& section, const FxSmileDynamics& dynamics) {
        const Rate f = section.forward();
        const Real slope = totalVolSlope(section, f);
        QL_REQUIRE(std::fabs(slope) > 1.0e-12,
                   "the smile has no slope at the forward: the skew stickiness ratio is undefined");
        return 1.0 + dynamics.volForwardSensitivity(section, f) / slope;
    }

}
