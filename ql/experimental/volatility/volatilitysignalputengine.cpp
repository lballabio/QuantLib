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

/*! \file volatilitysignalputengine.cpp */

#include <ql/exercise.hpp>
#include <ql/experimental/volatility/volatilitysignalputengine.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/settings.hpp>
#include <cmath>
#include <utility>

namespace QuantLib {

    VolatilitySignalPutEngine::VolatilitySignalPutEngine(
        Handle<Quote> spot,
        Handle<YieldTermStructure> dividendYield,
        Handle<YieldTermStructure> riskFreeRate,
        Handle<Quote> lowVolatility,
        Handle<Quote> highVolatility,
        Handle<Quote> highVolatilityProbability,
        DayCounter volatilityDayCounter)
    : spot_(std::move(spot)), dividendYield_(std::move(dividendYield)),
      riskFreeRate_(std::move(riskFreeRate)), lowVolatility_(std::move(lowVolatility)),
      highVolatility_(std::move(highVolatility)),
      highVolatilityProbability_(std::move(highVolatilityProbability)),
      volatilityDayCounter_(std::move(volatilityDayCounter)) {
        QL_REQUIRE(!volatilityDayCounter_.empty(), "empty volatility day counter");
        registerWith(spot_);
        registerWith(dividendYield_);
        registerWith(riskFreeRate_);
        registerWith(lowVolatility_);
        registerWith(highVolatility_);
        registerWith(highVolatilityProbability_);
        registerWith(Settings::instance().evaluationDate());
    }

    void VolatilitySignalPutEngine::calculate() const {
        QL_REQUIRE(arguments_.exercise->type() == Exercise::European,
                   "European exercise required");
        const auto payoff = ext::dynamic_pointer_cast<PlainVanillaPayoff>(arguments_.payoff);
        QL_REQUIRE(payoff && payoff->optionType() == Option::Put, "plain-vanilla put required");

        const Real spot = spot_->value();
        const Volatility low = lowVolatility_->value(), high = highVolatility_->value();
        const Probability p = highVolatilityProbability_->value();
        QL_REQUIRE(std::isfinite(spot) && spot > 0.0, "spot must be finite and positive");
        QL_REQUIRE(low >= 0.0 && high >= low && std::isfinite(high),
                   "require finite volatilities with 0 <= low <= high");
        QL_REQUIRE(p >= 0.0 && p <= 1.0, "high-volatility probability outside [0,1]");

        const Date today = Settings::instance().evaluationDate();
        const Date expiry = arguments_.exercise->lastDate();
        const Time t = volatilityDayCounter_.yearFraction(today, expiry);
        QL_REQUIRE(t >= 0.0, "negative time to expiry");
        const DiscountFactor dr = riskFreeRate_->discount(expiry) / riskFreeRate_->discount(today);
        const DiscountFactor dq =
            dividendYield_->discount(expiry) / dividendYield_->discount(today);
        const Real forward = spot * dq / dr;
        const Real sqrtT = std::sqrt(t);
        const Real lowStdDev = low * sqrtT, highStdDev = high * sqrtT;
        const Real strike = payoff->strike();

        results_.value = (1.0 - p) * blackFormula(Option::Put, strike, forward, lowStdDev, dr)
                         + p * blackFormula(Option::Put, strike, forward, highStdDev, dr);
        const Real lowDelta =
            blackFormulaForwardDerivative(Option::Put, strike, forward, lowStdDev);
        const Real highDelta =
            blackFormulaForwardDerivative(Option::Put, strike, forward, highStdDev);
        results_.delta = dq * ((1.0 - p) * lowDelta + p * highDelta);
        results_.valuationDate = today;
    }

}
