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

#include <ql/errors.hpp>
#include <ql/experimental/risk/bmstxohedgeratio.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace QuantLib {

    BmsTxoHedgeRatio::BmsTxoHedgeRatio(const Coefficients& coefficients, Real adjustmentWeight)
    : coefficients_(coefficients), adjustmentWeight_(adjustmentWeight) {
        QL_REQUIRE(adjustmentWeight >= 0.0 && adjustmentWeight <= 1.0,
                   "adjustment weight must be in [0,1]");
        for (Real c : coefficients_)
            QL_REQUIRE(std::isfinite(c), "non-finite hedge coefficient");
    }

    Real BmsTxoHedgeRatio::hedgeRatio(Option::Type type, Real strike, Real forward,
                                      Time timeToExpiry, DiscountFactor discount,
                                      Volatility impliedVolatility, Volatility flatVolatility,
                                      const MarketState& state) const {
        QL_REQUIRE(type == Option::Call || type == Option::Put, "unknown option type");
        QL_REQUIRE(std::isfinite(strike) && strike > 0.0, "strike must be finite and positive");
        QL_REQUIRE(std::isfinite(forward) && forward > 0.0, "forward must be finite and positive");
        QL_REQUIRE(std::isfinite(timeToExpiry) && timeToExpiry > 0.0,
                   "time to expiry must be finite and positive");
        QL_REQUIRE(std::isfinite(discount) && discount > 0.0, "invalid discount factor");
        QL_REQUIRE(std::isfinite(impliedVolatility) && impliedVolatility >= 0.0,
                   "invalid implied volatility");
        QL_REQUIRE(std::isfinite(flatVolatility) && flatVolatility > 0.0,
                   "invalid flat volatility");
        QL_REQUIRE(std::isfinite(state.standardizedMove) && std::isfinite(state.relativeVolatility)
                   && std::isfinite(state.volatilityChange) && std::isfinite(state.spotBasis)
                   && std::isfinite(state.leverage), "non-finite market state");

        const Real sqrtTime = std::sqrt(timeToExpiry);
        const Real stdDev = impliedVolatility * sqrtTime;
        const Real delta = stdDev == 0.0 && forward == strike ?
            Real(0.5 * Integer(type) * discount) :
            blackFormulaForwardDerivative(type, strike, forward, stdDev, discount);
        const Real p = std::clamp<Real>(delta / discount + (type == Option::Put ? 1.0 : 0.0),
                                        1e-12, 1.0 - 1e-12);
        const Real g = discount * NormalDistribution()(InverseCumulativeNormal()(p));
        const Real m = 2.0 * p - 1.0;
        const Real dailyVol = flatVolatility / std::sqrt(252.0);
        const Real vega = g * sqrtTime;
        const Real gammaDay = g * dailyVol / std::max<Real>(stdDev, 0.002);
        const Real move = std::clamp<Real>(state.standardizedMove, -2.5, 2.5);
        const Real leverage = std::clamp<Real>(state.leverage, -6.0, 2.0);
        const Coefficients features = {
            g, g*m, vega, gammaDay, gammaDay*m, g*m*m, g*state.relativeVolatility,
            g*state.volatilityChange, gammaDay*move, vega*leverage, g*state.spotBasis,
            g*std::clamp<Real>(impliedVolatility - flatVolatility, -0.65, 0.65)
        };

        const Real radius = std::clamp<Real>(
            1.5 * dailyVol * std::exp(0.25 * state.relativeVolatility), 0.003, 0.09);
        const auto shockedPrice = [&](Real logMove) -> Real {
            const Volatility vol = std::clamp<Real>(impliedVolatility + 0.5 * leverage * logMove,
                                                    0.008, 3.0);
            return blackFormula(type, strike, forward * std::exp(logMove),
                                vol * sqrtTime, discount);
        };
        const Real secant = (shockedPrice(radius) - shockedPrice(-radius)) /
                            (2.0 * forward * std::sinh(radius));
        const Real correction = std::inner_product(features.begin(), features.end(),
                                                   coefficients_.begin(), Real(secant - delta));
        const Real adjusted = std::clamp<Real>(delta + std::clamp<Real>(correction, -0.35, 0.0),
                                               -1.5, 1.5);
        const Real blend = std::clamp<Real>(adjustmentWeight_ * (adjusted - delta), -0.30, 0.30);
        return std::clamp<Real>(delta + blend, -1.5, 1.5);
    }

}
