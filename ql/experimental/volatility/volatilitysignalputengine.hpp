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

/*! \file volatilitysignalputengine.hpp
    \brief European put prices conditional on a public volatility signal
*/

#ifndef quantlib_volatility_signal_put_engine_hpp
#define quantlib_volatility_signal_put_engine_hpp

#include <ql/handle.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/quote.hpp>
#include <ql/termstructures/yieldtermstructure.hpp>
#include <ql/time/daycounter.hpp>

namespace QuantLib {

    //! European put engine for two conditional lognormal volatility regimes.
    /*! At valuation, the high-volatility regime has conditional risk-neutral
        probability p. Each regime has a constant volatility until expiry and
        uses the same spot, risk-free discount curve and continuous dividend
        yield curve. The option value is (1-p) times the low-volatility Black
        put plus p times the high-volatility Black put. The caller supplies p
        given the public information available at the valuation date.

        Prices are expressed at the evaluation date. Both curves must cover
        that date. The volatility day counter measures the remaining term.
        Spot delta holds the conditional probability and both volatilities
        fixed and uses the Black forward derivative for each component.

        \author Abdelmalik Berrada
        \ingroup vanillaengines
    */
    class VolatilitySignalPutEngine : public VanillaOption::engine {
      public:
        VolatilitySignalPutEngine(Handle<Quote> spot,
                                  Handle<YieldTermStructure> dividendYield,
                                  Handle<YieldTermStructure> riskFreeRate,
                                  Handle<Quote> lowVolatility,
                                  Handle<Quote> highVolatility,
                                  Handle<Quote> highVolatilityProbability,
                                  DayCounter volatilityDayCounter);
        void calculate() const override;

      private:
        Handle<Quote> spot_;
        Handle<YieldTermStructure> dividendYield_, riskFreeRate_;
        Handle<Quote> lowVolatility_, highVolatility_, highVolatilityProbability_;
        DayCounter volatilityDayCounter_;
    };

}

#endif
